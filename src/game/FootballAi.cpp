#include "game/FootballAi.h"

#include "game/BallComponent.h"

#include <algorithm>
#include <cmath>
#include <random>

using namespace DirectX;

namespace ge::football
{
	using ai::Status;
	using ai::TickContext;

	// ---------------------------------------------------------------------------------------------
	// Difficulty
	// ---------------------------------------------------------------------------------------------

	AiProfile GetDefaultProfile(int level)
	{
		// Beginner .. Championship. The opponents get sharper senses and better reads, not faster legs
		// (speed already grows with the passes played).
		static const AiProfile kProfiles[5] = {
			//  reaction  vision  shoulder  eyes   intercept  get open
			{ 0.45f, 55.f, 3.0f, 0.0f, 600.f, 250.f },
			{ 0.35f, 60.f, 2.4f, 0.25f, 650.f, 300.f },
			{ 0.28f, 70.f, 1.8f, 0.5f, 700.f, 350.f },
			{ 0.22f, 80.f, 1.3f, 0.7f, 750.f, 400.f },
			{ 0.16f, 90.f, 0.9f, 0.9f, 800.f, 450.f },
		};
		return kProfiles[std::clamp(level, 0, 4)];
	}

	// ---------------------------------------------------------------------------------------------
	// World helpers
	// ---------------------------------------------------------------------------------------------

	XMFLOAT2 World::PointOnBallPath(const XMFLOAT2& location) const
	{
		const float speed = std::hypot(BallVelocity.x, BallVelocity.y);
		if (speed < 50.f)
		{
			return { Ball.x, Ball.y };
		}
		// Rough distance the ball still has in it, so nobody runs to a point it will never reach.
		const float remaining = std::clamp(speed * speed / 300.f + 200.f, 200.f, 4500.f);
		const XMFLOAT2 direction = { BallVelocity.x / speed, BallVelocity.y / speed };
		const float along = std::clamp((location.x - Ball.x) * direction.x + (location.y - Ball.y) * direction.y, 0.f, remaining);
		return { Ball.x + direction.x * along, Ball.y + direction.y * along };
	}

	float World::GetZoneGap(const XMFLOAT2& p) const
	{
		return p.x * ZoneNormal.x + p.y * ZoneNormal.y - ZonePlane;
	}

	bool World::IsPlayable(const XMFLOAT2& p, float margin) const
	{
		if (HasZone && GetZoneGap(p) < margin)
		{
			return false;
		}
		if (HasCorridor && std::fabs(p.x * CorridorSide.x + p.y * CorridorSide.y - CorridorCentre) > CorridorHalfWidth - margin)
		{
			return false;
		}
		return true;
	}

	const char* ToString(FriendType type)
	{
		switch (type)
		{
		case FriendType::Shield: return "F1 shields";
		case FriendType::Darts: return "F2 darts about";
		case FriendType::Runs: return "F3 runs one way";
		case FriendType::ArmsCrossed: return "F4 arms crossed";
		default: return "plain";
		}
	}

	const char* ToString(EnemyType type)
	{
		switch (type)
		{
		case EnemyType::SideTrap: return "E1 side trap";
		case EnemyType::LaneBlocker: return "E2 lane, slow";
		case EnemyType::Shadow: return "E3 hides behind";
		default: return "plain";
		}
	}

	float TackleSettings::GetWindUp(int level, int levelCount) const
	{
		const float t = levelCount > 1 ? std::clamp((float)(level - 1) / (float)(levelCount - 1), 0.f, 1.f) : 0.f;
		return std::max(WindUp + (WindUpHardest - WindUp) * t, 0.3f);
	}

	float GetEnemyReactionTime(EnemyType type, const AiProfile& profile)
	{
		switch (type)
		{
		case EnemyType::SideTrap: return 0.5f * profile.ReactionTime;		// jumps into the lane the moment the pass goes
		case EnemyType::LaneBlocker: return std::max(profile.ReactionTime, 0.5f);	// half a second behind every change
		case EnemyType::Shadow: return 0.5f * profile.ReactionTime;		// "immediately" when the passer looks at him
		default: return profile.ReactionTime;
		}
	}

	namespace
	{
		const World& GetWorld(TickContext& context) { return context.GetWorld<World>(); }
		int GetIndex(TickContext& context) { return context.Board.Get<int>(keys::Index, -1); }

		float Distance(const XMFLOAT2& a, const XMFLOAT2& b) { return std::hypot(b.x - a.x, b.y - a.y); }
		XMFLOAT2 Flat(const XMFLOAT3& v) { return { v.x, v.y }; }

		float WrapDegrees(float angle)
		{
			angle = std::fmod(angle + 180.f, 360.f);
			return angle < 0.f ? angle + 180.f : angle - 180.f;
		}

		float Random(TickContext& context, float low, float high)
		{
			std::uniform_real_distribution<float> distribution(low, high);
			return distribution(context.Random());
		}

		// ---- Outputs ----

		void MoveTo(TickContext& context, const XMFLOAT2& target, float speed)
		{
			context.Board.Set(keys::MoveTarget, target);
			context.Board.Set(keys::MoveSpeed, speed);
		}

		void Stand(TickContext& context)
		{
			context.Board.Erase(keys::MoveTarget);
			context.Board.Erase(keys::MoveSpeed);
		}

		void FaceAndLook(TickContext& context, const XMFLOAT2& target)
		{
			context.Board.Set(keys::FaceTarget, target);
			context.Board.Set(keys::LookTarget, target);
		}

		/** The arms this think (the Game Manager hands it to the bot and clears it). */
		void SetHeldPose(TickContext& context, HeldPose pose)
		{
			context.Board.Set(keys::HeldPose, (int)pose);
		}

		XMFLOAT2 Normalized(const XMFLOAT2& v)
		{
			const float length = std::max(std::hypot(v.x, v.y), 0.001f);
			return { v.x / length, v.y / length };
		}

		// ---- Beliefs (opponents act on what they have seen, not on the truth) ----

		/** Where the agent believes something is (last seen there); false if it has never seen it. */
		bool Believed(TickContext& context, uint32_t id, XMFLOAT2& out)
		{
			const ai::KnownStimulus* known = context.Self.Senses.Find(id);
			if (known == nullptr)
			{
				return false;
			}
			out = Flat(known->Position);
			return true;
		}

		/** The ball where the agent thinks it is now: last seen, carried on by its speed for a moment. */
		XMFLOAT2 BelievedBall(TickContext& context)
		{
			const World& world = GetWorld(context);
			if (context.Self.Senses.Find(world.BallId) == nullptr)
			{
				return Flat(world.Ball);	// never seen at all (just spawned): it is where the play is
			}
			return Flat(context.Self.Senses.Predict(world.BallId, context.Time, 0.6f));
		}

		XMFLOAT2 BelievedPlayer(TickContext& context)
		{
			const World& world = GetWorld(context);
			XMFLOAT2 player;
			return Believed(context, world.PlayerId, player) ? player : world.Player;
		}

		// =========================================================================================
		// Opponents
		// =========================================================================================

		const BotFacts* GetMe(TickContext& context)
		{
			const World& world = GetWorld(context);
			const int index = GetIndex(context);
			return index >= 0 && index < (int)world.Enemies.size() ? &world.Enemies[(size_t)index] : nullptr;
		}

		/** Where the agent believes the team-mate it marks is (his place in the layout if never seen). */
		bool BelievedMan(TickContext& context, XMFLOAT2& out)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (me == nullptr || me->MarkedFriend < 0 || me->MarkedFriend >= (int)world.Friends.size())
			{
				return false;
			}
			const BotFacts& man = world.Friends[(size_t)me->MarkedFriend];
			if (!Believed(context, man.Id, out))
			{
				out = man.Home;
			}
			return true;
		}

		bool IsNotDefending(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			return me == nullptr || world.CurrentPhase == Phase::Idle || world.CurrentPhase == Phase::GameOver
				|| world.HolderEnemy == GetIndex(context) || me->MarkedFriend < 0;
		}

		Status StandAndWatchPlayer(TickContext& context)
		{
			Stand(context);
			FaceAndLook(context, GetWorld(context).Player);
			return Status::Running;
		}

		// ---- 0. Tackle (only while the player has the ball) ----

		TacklePhase GetTacklePhase(TickContext& context)
		{
			return (TacklePhase)context.Board.Get<int>(keys::TacklePhase, 0);
		}

		void SetTacklePhase(TickContext& context, TacklePhase phase)
		{
			if (phase == TacklePhase::None)
			{
				context.Board.Erase(keys::TacklePhase);
			}
			else
			{
				context.Board.Set(keys::TacklePhase, (int)phase);
			}
		}

		void StartTackle(TickContext& context, bool fake)
		{
			const World& world = GetWorld(context);
			SetTacklePhase(context, TacklePhase::WindUp);
			context.Board.Set("TackleStart", (float)context.Time);
			context.Board.Set("TackleFake", fake);
			context.Board.Set("TackleWindUp", world.Tackles.GetWindUp(world.Level, world.LevelCount));
		}

		/**
		 * In a tackle already (it is seen through to the end), or the moment for one has come: the player
		 * has the ball, he is close (closer still unless he has only just received it), this opponent saw
		 * him a moment ago, and the roll says go. One roll per moment: missing it sets a short wait.
		 */
		bool ShouldTackle(TickContext& context)
		{
			if (GetTacklePhase(context) != TacklePhase::None)
			{
				return true;
			}
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			const TackleSettings& tackles = world.Tackles;
			if (me == nullptr || world.CurrentPhase != Phase::PlayerHasBall)
			{
				return false;
			}
			if (world.ForceTackleEnemy == GetIndex(context))
			{
				StartTackle(context, world.ForceFake);
				return true;
			}
			const int type = std::clamp((int)me->Type, 0, kEnemyTypeCount - 1);
			if (!tackles.Enabled || !tackles.ByType[type] || (!world.Endless && world.Level < tackles.FromLevel)
				|| context.Time < (double)context.Board.Get<float>("TackleReadyAt", -1.f))
			{
				return false;
			}
			const ai::KnownStimulus* player = context.Self.Senses.Find(world.PlayerId);
			if (player == nullptr || (tackles.NeedsToSee && context.Time - player->LastSeenTime > 0.25))
			{
				return false;
			}
			const bool onReceive = world.PhaseTime < tackles.ReceiveWindow;
			const float within = onReceive ? std::max(tackles.OnReceiveDistance, tackles.CloseDistance) : tackles.CloseDistance;
			if (Distance(me->Position, Flat(player->Position)) > within)
			{
				context.Board.Set("TackleRolled", false);
				return false;
			}
			if (context.Board.Get<bool>("TackleRolled"))
			{
				return false;
			}
			context.Board.Set("TackleRolled", true);
			if (Random(context, 0.f, 1.f) >= tackles.Chance)
			{
				context.Board.Set("TackleReadyAt", (float)context.Time + 1.f);
				return false;
			}
			StartTackle(context, Random(context, 0.f, 1.f) < tackles.FakeChance);
			return true;
		}

		Status Tackle(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			const TackleSettings& tackles = world.Tackles;
			if (me == nullptr)
			{
				SetTacklePhase(context, TacklePhase::None);
				return Status::Failure;
			}
			const float t = (float)(context.Time - (double)context.Board.Get<float>("TackleStart"));
			const float windUp = context.Board.Get<float>("TackleWindUp", tackles.WindUp);
			const bool fake = context.Board.Get<bool>("TackleFake");
			const XMFLOAT2 player = BelievedPlayer(context);

			if (t < windUp)
			{
				// The tell: low, weight forward, eyes on the man. He hardly moves.
				SetTacklePhase(context, TacklePhase::WindUp);
				Stand(context);
				FaceAndLook(context, player);
				SetHeldPose(context, HeldPose::Crouch);
				return Status::Running;
			}
			if (fake)
			{
				// The fake: he rises again instead of going in, and is ready again sooner.
				if (t < windUp + 0.3f)
				{
					SetTacklePhase(context, TacklePhase::FakeRise);
					Stand(context);
					FaceAndLook(context, player);
					return Status::Running;
				}
				SetTacklePhase(context, TacklePhase::None);
				context.Board.Set("TackleReadyAt", (float)context.Time + 0.5f * tackles.Cooldown);
				return Status::Success;
			}
			if (t < windUp + tackles.LungeTime)
			{
				// The lunge: straight at where he expects the player to be, the direction fixed when it starts.
				if (GetTacklePhase(context) != TacklePhase::Lunge)
				{
					const XMFLOAT2 ahead = Flat(context.Self.Senses.Predict(world.PlayerId, context.Time, 0.15f));
					context.Board.Set("TackleDirection", Normalized({ ahead.x - me->Position.x, ahead.y - me->Position.y }));
				}
				SetTacklePhase(context, TacklePhase::Lunge);
				const XMFLOAT2 direction = context.Board.Get<XMFLOAT2>("TackleDirection");
				const float speed = tackles.LungeDistance / std::max(tackles.LungeTime, 0.05f);
				context.Board.Set(keys::LungeVelocity, XMFLOAT2{ direction.x * speed, direction.y * speed });
				Stand(context);
				context.Board.Set(keys::FaceTarget, XMFLOAT2{ me->Position.x + direction.x * 100.f, me->Position.y + direction.y * 100.f });
				SetHeldPose(context, HeldPose::Lunge);
				return Status::Running;
			}
			context.Board.Erase(keys::LungeVelocity);
			if (t < windUp + tackles.LungeTime + tackles.Recovery)
			{
				// Getting up: rooted to the spot, still low for the first half.
				SetTacklePhase(context, TacklePhase::Recover);
				Stand(context);
				if (t < windUp + tackles.LungeTime + 0.5f * tackles.Recovery)
				{
					SetHeldPose(context, HeldPose::Crouch);
				}
				return Status::Running;
			}
			SetTacklePhase(context, TacklePhase::None);
			context.Board.Set("TackleReadyAt", (float)context.Time + tackles.Cooldown);
			return Status::Success;
		}

		// ---- 1. Cut out the pass ----

		/** Has it seen the ball moving fast, recently? From its own eyes only, not from the game's state. */
		bool HasSeenBallMoving(TickContext& context)
		{
			const ai::KnownStimulus* ball = context.Self.Senses.Find(GetWorld(context).BallId);
			return ball != nullptr && context.Time - ball->LastSeenTime < 0.3 && std::hypot(ball->Velocity.x, ball->Velocity.y) > 150.f;
		}

		bool HasSeenPassComing(TickContext& context)
		{
			const World& world = GetWorld(context);
			if (world.CurrentPhase != Phase::BallInPlay || !world.Moving)
			{
				return false;
			}
			// It has to have seen the ball recently, and seen it moving (a reaction time ago).
			return HasSeenBallMoving(context);
		}

		/**
		 * The earliest point on the ball's path (as the agent saw it) that it can reach before the ball
		 * does, within its InterceptRange. Uses the ball's own roll model, so the slowing ball is
		 * accounted for: a hard pass is hard to catch, a weak one is not.
		 */
		Status FindInterceptPoint(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			const ai::KnownStimulus* ball = context.Self.Senses.Find(world.BallId);
			if (me == nullptr || ball == nullptr)
			{
				return Status::Failure;
			}
			const XMFLOAT2 from = Flat(context.Self.Senses.Predict(world.BallId, context.Time, 0.6f));
			const float speed = std::hypot(ball->Velocity.x, ball->Velocity.y);
			if (speed < 1.f)
			{
				return Status::Failure;
			}
			const XMFLOAT2 direction = { ball->Velocity.x / speed, ball->Velocity.y / speed };
			const float sprint = world.EnemySpeed * 1.25f;

			for (float along = 0.f; along < 4500.f; along += 60.f)
			{
				float ballTime = along / speed;
				if (world.BallModel != nullptr)
				{
					const float speedThere = world.BallModel->GetSpeedAfter(speed, along);
					if (speedThere <= 1.f)
					{
						break;	// it stops before here
					}
					ballTime = world.BallModel->GetRollTime(speed, speedThere);
				}
				const XMFLOAT2 point = { from.x + direction.x * along, from.y + direction.y * along };
				const float run = std::max(Distance(me->Position, point) - world.EnemyReach * 0.8f, 0.f);
				if (run > world.Profile.InterceptRange)
				{
					continue;
				}
				if (run / sprint + 0.1f <= ballTime)
				{
					context.Board.Set("InterceptPoint", point);
					return Status::Success;
				}
			}
			context.Board.Erase("InterceptPoint");
			return Status::Failure;
		}

		Status SprintToBallPath(TickContext& context)
		{
			const World& world = GetWorld(context);
			MoveTo(context, context.Board.Get<XMFLOAT2>("InterceptPoint"), world.EnemySpeed * 1.25f);
			FaceAndLook(context, BelievedBall(context));
			return Status::Running;
		}

		// ---- 2. Close down ----

		bool HasMyManJustPassed(TickContext& context)
		{
			if (context.Board.Get<bool>("ClosingDown"))
			{
				return true;
			}
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			// The marker of the team-mate who has just passed back was standing aside to let the pass
			// through. Once the ball is past, he steps back in, quickly, so that man is not free again.
			if (me == nullptr || me->MarkedFriend < 0 || me->MarkedFriend != world.LastPasserFriend
				|| std::fabs(me->MarkSide) <= 60.f || context.Board.Get<bool>("Tightened"))
			{
				return false;
			}
			const XMFLOAT2 man = world.Friends[(size_t)me->MarkedFriend].Position;
			return world.CurrentPhase != Phase::Returning || Distance(Flat(world.Ball), man) > me->MarkDistance + 250.f;
		}

		/** The spot between the passer and its man that blocks the pass, from its beliefs. */
		XMFLOAT2 GetMarkSpot(TickContext& context, const XMFLOAT2& man, float markDistance, float markSide)
		{
			const XMFLOAT2 passer = BelievedPlayer(context);
			const float length = std::max(Distance(passer, man), 0.001f);
			const XMFLOAT2 toPasser = { (passer.x - man.x) / length, (passer.y - man.y) / length };
			const XMFLOAT2 side = { -toPasser.y, toPasser.x };
			return { man.x + toPasser.x * markDistance + side.x * markSide, man.y + toPasser.y * markDistance + side.y * markSide };
		}

		Status CloseDown(TickContext& context)
		{
			const World& world = GetWorld(context);
			if (context.IsFirstTick())
			{
				context.Board.Set("ClosingDown", true);
				context.Board.Set("Tightened", true);	// stays tight until the next layout
				context.Board.Set("CloseSide", Random(context, -30.f, 30.f));
			}
			XMFLOAT2 man;
			const BotFacts* me = GetMe(context);
			if (me == nullptr || !BelievedMan(context, man))
			{
				return Status::Failure;
			}
			const XMFLOAT2 spot = GetMarkSpot(context, man, world.TightMarkDistance, context.Board.Get<float>("CloseSide"));
			if (Distance(me->Position, spot) < 60.f)
			{
				context.Board.Set("ClosingDown", false);
				return Status::Success;
			}
			MoveTo(context, spot, world.EnemySpeed * world.CloseDownSpeedScale);
			return Status::Running;
		}

		// ---- 3. Mark the lane ----

		bool IsFreeToMove(TickContext& context)
		{
			const World& world = GetWorld(context);
			return world.Moving || world.Endless;
		}

		/**
		 * How directly the passer is looking at the man this agent marks, 0..1, from what it saw of the
		 * passer (his facing, a reaction time ago). A scanning player who looks at a team-mate draws that
		 * team-mate's marker into the lane: look one way, pass the other.
		 */
		Status ReadThePassersEyes(TickContext& context)
		{
			const World& world = GetWorld(context);
			const ai::KnownStimulus* passer = context.Self.Senses.Find(world.PlayerId);
			XMFLOAT2 man;
			float threat = 0.f;
			if (passer != nullptr && context.Time - passer->LastSeenTime < 1.0 && BelievedMan(context, man))
			{
				const float toMan = XMConvertToDegrees(std::atan2(man.y - passer->Position.y, man.x - passer->Position.x));
				threat = std::clamp(1.f - std::fabs(WrapDegrees(passer->Yaw - toMan)) / 30.f, 0.f, 1.f);
			}
			context.Board.Set("EyesOnMyMan", threat);

			// E3: eye contact. The passer's view (as this defender saw it) points at the defender himself,
			// within 12 degrees: he steps into the lane at once and stays there a moment.
			const BotFacts* me = GetMe(context);
			if (me != nullptr && (EnemyType)me->Type == EnemyType::Shadow && passer != nullptr && context.Time - passer->LastSeenTime < 0.5)
			{
				const float toMe = XMConvertToDegrees(std::atan2(me->Position.y - passer->Position.y, me->Position.x - passer->Position.x));
				if (std::fabs(WrapDegrees(passer->Yaw - toMe)) < 12.f)
				{
					context.Board.Set("EyeContactUntil", (float)context.Time + 1.5f);
				}
			}
			return Status::Success;
		}

		Status HoldThePassingLane(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			XMFLOAT2 man;
			if (me == nullptr || !BelievedMan(context, man))
			{
				return Status::Failure;
			}
			const bool tightened = context.Board.Get<bool>("Tightened");
			float distance = tightened ? world.TightMarkDistance : me->MarkDistance;
			float side = tightened ? context.Board.Get<float>("CloseSide") : me->MarkSide;
			// Reading the eyes: step towards the lane (less to the side, a little closer to the man).
			// E1 keeps his gap to the side whatever the passer looks at: the open lane is his trap. E3 does
			// not creep: he waits behind his man until the passer looks at him.
			const EnemyType type = (EnemyType)me->Type;
			float read = world.Profile.ReadTheEyes * context.Board.Get<float>("EyesOnMyMan");
			if (type == EnemyType::SideTrap || type == EnemyType::Shadow)
			{
				read = 0.f;
			}
			float speedScale = 1.f + 0.3f * read;
			if (type == EnemyType::Shadow && context.Time < (double)context.Board.Get<float>("EyeContactUntil", -1.f))
			{
				// Seen looking at: out from behind his man, straight onto the lane.
				distance = world.TightMarkDistance;
				side = 0.f;
				speedScale = 1.6f;
			}
			side *= 1.f - read;
			distance *= 1.f - 0.3f * read;
			const XMFLOAT2 spot = GetMarkSpot(context, man, distance, side);
			context.Board.Set("MarkSpot", spot);
			MoveTo(context, spot, world.EnemySpeed * speedScale);
			context.Board.Set(keys::FaceTarget, BelievedBall(context));
			return Status::Running;
		}

		Status HoldPosition(TickContext& context)
		{
			Stand(context);
			context.Board.Set(keys::FaceTarget, BelievedBall(context));
			return Status::Running;
		}

		// ---- Alongside: the eyes ----

		bool IsTimeToCheckShoulder(TickContext& context)
		{
			// Not while it can see a pass travelling: then the ball is all that matters. Judged from its
			// own eyes: a defender who is looking over his shoulder when the pass is struck does not
			// know it is on its way, finishes his glance, and only reacts once he has turned back and
			// seen it. That is the moment a scanning passer can use.
			if (HasSeenBallMoving(context) || GetTacklePhase(context) != TacklePhase::None)
			{
				return false;
			}
			return context.Board.Get<bool>("Glancing") || context.Time >= (double)context.Board.Get<float>("NextCheck");
		}

		Status GlanceAtMyMan(TickContext& context)
		{
			const World& world = GetWorld(context);
			if (context.IsFirstTick())
			{
				context.Board.Set("GlanceTime", Random(context, 0.35f, 0.55f));
				context.Board.Set("Glancing", true);
			}
			XMFLOAT2 man;
			if (BelievedMan(context, man))
			{
				context.Board.Set(keys::LookTarget, man);
			}
			if (context.GetTimeInAction() < context.Board.Get<float>("GlanceTime"))
			{
				return Status::Running;
			}
			const float interval = world.Profile.ShoulderCheckInterval * Random(context, 0.7f, 1.3f);
			context.Board.Set("NextCheck", (float)context.Time + interval);
			context.Board.Set("Glancing", false);
			return Status::Success;
		}

		Status WatchTheBall(TickContext& context)
		{
			context.Board.Set(keys::LookTarget, BelievedBall(context));
			return Status::Running;
		}

		std::unique_ptr<ai::BehaviorTree> BuildOpponentTree()
		{
			ai::TreeBuilder b("Opponent");
			b.Selector("Opponent");
				b.If("Not defending (holding the ball, no man, out of play)", IsNotDefending);
					b.Action("Stand, watch the player", StandAndWatchPlayer);
				b.End();
				b.Parallel("Defend");
					b.Selector("Decide");
						b.Sequence("Tackle");
							b.Condition("Moment to tackle (or in one)?", ShouldTackle);
							b.Action("Crouch, lunge, recover", Tackle);
						b.End();
						b.Sequence("Cut out the pass");
							b.Condition("Seen a pass coming?", HasSeenPassComing);
							b.Action("Find where to cut it", FindInterceptPoint);
							b.Action("Sprint to the ball's path", SprintToBallPath);
						b.End();
						b.Sequence("Close down");
							b.Condition("My man has just passed?", HasMyManJustPassed);
							b.Action("Close him down", CloseDown);
						b.End();
						b.Sequence("Mark the lane");
							b.Condition("Free to move?", IsFreeToMove);
							b.Action("Read the passer's eyes", ReadThePassersEyes);
							b.Action("Hold the passing lane", HoldThePassingLane);
						b.End();
						b.Action("Hold position", HoldPosition);
					b.End();
					b.Selector("Eyes");
						b.Sequence("Check my shoulder");
							b.Condition("Time to look?", IsTimeToCheckShoulder);
							b.Action("Glance at my man", GlanceAtMyMan);
						b.End();
						b.Action("Watch the ball", WatchTheBall);
					b.End();
				b.End();
			b.End();
			return b.Build();
		}

		// =========================================================================================
		// Team-mates
		// =========================================================================================

		const BotFacts* GetMeFriend(TickContext& context)
		{
			const World& world = GetWorld(context);
			const int index = GetIndex(context);
			return index >= 0 && index < (int)world.Friends.size() ? &world.Friends[(size_t)index] : nullptr;
		}

		bool IsHoldingTheBall(TickContext& context)
		{
			const World& world = GetWorld(context);
			return world.CurrentPhase == Phase::BotHasBall && world.HolderFriend == GetIndex(context);
		}

		Status WaitToPassBack(TickContext& context)
		{
			Stand(context);
			FaceAndLook(context, GetWorld(context).Player);
			return Status::Running;
		}

		bool IsOutOfPlay(TickContext& context)
		{
			const World& world = GetWorld(context);
			return GetMeFriend(context) == nullptr || world.CurrentPhase == Phase::Idle || world.CurrentPhase == Phase::GameOver;
		}

		Status StandStill(TickContext& context)
		{
			Stand(context);
			FaceAndLook(context, Flat(GetWorld(context).Ball));
			return Status::Running;
		}

		bool IsThePassForMe(TickContext& context)
		{
			const World& world = GetWorld(context);
			return world.CurrentPhase == Phase::BallInPlay && world.Moving && world.ReceiverFriend == GetIndex(context);
		}

		Status MeetTheBall(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			MoveTo(context, world.PointOnBallPath(me->Position), world.FriendlySpeed * 1.3f);
			FaceAndLook(context, Flat(world.Ball));
			return Status::Running;
		}

		/** How good a spot is to receive a pass from the player. */
		float ScoreSpot(const World& world, const BotFacts& me, uint32_t myId, const XMFLOAT2& spot)
		{
			// An open lane is what matters most: how close the nearest opponent comes to the pass.
			const float lane = world.Grid.SegmentClearance(world.Player, spot, 600.f, kTagOpponent);
			std::vector<ai::SpatialGrid::Item> near;
			world.Grid.QueryRadius(spot, 600.f, kTagOpponent | kTagTeammate, near);
			float nearestOpponent = 600.f;
			float nearestTeammate = 600.f;
			for (const ai::SpatialGrid::Item& item : near)
			{
				const float distance = Distance(item.Position, spot);
				if ((item.Tags & kTagOpponent) != 0)
				{
					nearestOpponent = std::min(nearestOpponent, distance);
				}
				else if (item.Id != myId)
				{
					nearestTeammate = std::min(nearestTeammate, distance);
				}
			}
			const float passDistance = Distance(world.Player, spot);
			const float outOfRange = std::max(world.MinPassDistance - passDistance, 0.f) + std::max(passDistance - world.MaxPassDistance, 0.f);
			float score = lane + 0.4f * nearestOpponent - 0.35f * Distance(spot, me.Home) - outOfRange - std::max(300.f - nearestTeammate, 0.f);
			if (world.HasZone && world.GetZoneGap(spot) < world.MinZoneGap)
			{
				score -= 2000.f;
			}
			return score;
		}

		bool CanLookForSpace(TickContext& context)
		{
			return GetWorld(context).Moving;
		}

		/**
		 * Every so often: score a ring of spots around its place in the layout and pick the best. Keeps
		 * the current spot unless a new one is clearly better, so it does not dither between two.
		 */
		Status LookForSpace(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			if (me == nullptr)
			{
				return Status::Failure;
			}
			const bool hasSpot = context.Board.Has("OpenSpot");
			if (hasSpot && context.Time < (double)context.Board.Get<float>("NextSearch"))
			{
				return Status::Success;
			}
			context.Board.Set("NextSearch", (float)context.Time + Random(context, 0.6f, 1.0f));

			XMFLOAT2 best = hasSpot ? context.Board.Get<XMFLOAT2>("OpenSpot") : me->Home;
			float bestScore = ScoreSpot(world, *me, me->Id, best) + (hasSpot ? 40.f : 0.f);
			const float turn = Random(context, 0.f, XM_2PI);
			const float radius = world.Profile.GetOpenRadius;
			for (int ring = 0; ring <= 2; ++ring)
			{
				const float distance = radius * (float)ring / 2.f;
				const int count = ring == 0 ? 1 : 8;
				for (int i = 0; i < count; ++i)
				{
					const float angle = turn + XM_2PI * (float)i / (float)count;
					const XMFLOAT2 spot = { me->Home.x + distance * std::cos(angle), me->Home.y + distance * std::sin(angle) };
					const float score = ScoreSpot(world, *me, me->Id, spot);
					if (score > bestScore)
					{
						bestScore = score;
						best = spot;
					}
				}
			}
			context.Board.Set("OpenSpot", best);
			context.Board.Set("OpenScore", bestScore);
			return Status::Success;
		}

		Status MoveIntoSpace(TickContext& context)
		{
			const World& world = GetWorld(context);
			MoveTo(context, context.Board.Get<XMFLOAT2>("OpenSpot"), world.FriendlySpeed);
			FaceAndLook(context, Flat(world.Ball));
			return Status::Running;
		}

		FriendType GetFriendType(TickContext& context)
		{
			const BotFacts* me = GetMeFriend(context);
			return me != nullptr ? (FriendType)me->Type : FriendType::Plain;
		}

		bool CanMoveAbout(TickContext& context)
		{
			const World& world = GetWorld(context);
			return world.Moving || world.Endless;
		}

		/** The nearest active opponent to a point, or null. */
		const BotFacts* NearestOpponent(const World& world, const XMFLOAT2& point, float within)
		{
			const BotFacts* nearest = nullptr;
			float best = within;
			for (const BotFacts& enemy : world.Enemies)
			{
				const float distance = enemy.Active ? Distance(enemy.Position, point) : 1.0e9f;
				if (distance < best)
				{
					best = distance;
					nearest = &enemy;
				}
			}
			return nearest;
		}

		// ---- F4: arms crossed ----

		bool HasArmsCrossed(TickContext& context)
		{
			return GetFriendType(context) == FriendType::ArmsCrossed;
		}

		Status StandArmsCrossed(TickContext& context)
		{
			// He has given up on this one: no running, no meeting the ball, arms folded, watching the play.
			// The defender beside or behind him is the one set to steal a pass played to him.
			Stand(context);
			FaceAndLook(context, GetWorld(context).Player);
			SetHeldPose(context, HeldPose::Crossed);
			return Status::Running;
		}

		// ---- F1: shield ----

		/** A defender right behind him: within 3 m, and further from the passer than he is. */
		bool IsDefenderBehindMe(TickContext& context)
		{
			if (GetFriendType(context) != FriendType::Shield)
			{
				return false;
			}
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			const BotFacts* enemy = me != nullptr ? NearestOpponent(world, me->Position, 300.f) : nullptr;
			if (enemy == nullptr)
			{
				return false;
			}
			const XMFLOAT2 toPlayer = Normalized({ world.Player.x - me->Position.x, world.Player.y - me->Position.y });
			const float ahead = (enemy->Position.x - me->Position.x) * toPlayer.x + (enemy->Position.y - me->Position.y) * toPlayer.y;
			if (ahead > -20.f)
			{
				return false;
			}
			context.Board.Set("ShieldFrom", enemy->Position);
			return true;
		}

		Status HoldHimOff(TickContext& context)
		{
			// Keep the defender directly behind, one body length back: stand on the line from him to the
			// passer, facing the passer, arms out to feel where he is (and to keep him there).
			const World& world = GetWorld(context);
			const XMFLOAT2 enemy = context.Board.Get<XMFLOAT2>("ShieldFrom");
			const XMFLOAT2 toPlayer = Normalized({ world.Player.x - enemy.x, world.Player.y - enemy.y });
			const XMFLOAT2 spot = { enemy.x + toPlayer.x * 85.f, enemy.y + toPlayer.y * 85.f };
			if (CanMoveAbout(context))
			{
				MoveTo(context, spot, world.FriendlySpeed * 0.7f);
			}
			else
			{
				Stand(context);
			}
			FaceAndLook(context, world.Player);
			SetHeldPose(context, HeldPose::Shield);
			return Status::Running;
		}

		// ---- F3: runs one way ----

		bool IsRunner(TickContext& context)
		{
			return GetFriendType(context) == FriendType::Runs && CanMoveAbout(context);
		}

		Status RunOneWay(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			if (me == nullptr)
			{
				return Status::Failure;
			}
			// Once per layout: the most open of eight directions, judged 6 m out, and then he keeps going.
			if (!context.Board.Has("RunDirection"))
			{
				const float turn = Random(context, 0.f, XM_2PI);
				XMFLOAT2 best = { 1.f, 0.f };
				float bestScore = -1.0e9f;
				for (int i = 0; i < 8; ++i)
				{
					const float angle = turn + XM_2PI * (float)i / 8.f;
					const XMFLOAT2 direction = { std::cos(angle), std::sin(angle) };
					const XMFLOAT2 spot = { me->Position.x + direction.x * 600.f, me->Position.y + direction.y * 600.f };
					float score = ScoreSpot(world, *me, me->Id, spot) + 0.35f * Distance(spot, me->Home);	// distance from home is the point here
					if (!world.IsPlayable(spot, 300.f))
					{
						score -= 5000.f;
					}
					if (score > bestScore)
					{
						bestScore = score;
						best = direction;
					}
				}
				context.Board.Set("RunDirection", best);
			}
			const XMFLOAT2 direction = context.Board.Get<XMFLOAT2>("RunDirection");
			const XMFLOAT2 next = { me->Position.x + direction.x * 300.f, me->Position.y + direction.y * 300.f };
			// He stops where the run would take him out of passing range, into the stands or the zone.
			if (Distance(world.Player, next) > world.MaxPassDistance * 1.15f || !world.IsPlayable(next, 250.f))
			{
				Stand(context);
			}
			else
			{
				MoveTo(context, { me->Position.x + direction.x * 400.f, me->Position.y + direction.y * 400.f }, world.FriendlySpeed);
			}
			FaceAndLook(context, Flat(world.Ball));
			return Status::Running;
		}

		// ---- F2: darts about ----

		bool IsDarter(TickContext& context)
		{
			return GetFriendType(context) == FriendType::Darts && CanMoveAbout(context);
		}

		Status PickNextSpot(TickContext& context)
		{
			// Never settles: a new spot whenever he gets to the last one, and anyway every 1-2 s while a
			// defender is within 3 m of him (2-3 s otherwise). Always somewhere else (1.5 m away at least).
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			if (me == nullptr)
			{
				return Status::Failure;
			}
			const bool hasSpot = context.Board.Has("OpenSpot");
			const XMFLOAT2 current = hasSpot ? context.Board.Get<XMFLOAT2>("OpenSpot") : me->Position;
			const bool arrived = hasSpot && Distance(me->Position, current) < 60.f;
			if (hasSpot && !arrived && context.Time < (double)context.Board.Get<float>("NextSearch"))
			{
				return Status::Success;
			}
			const bool marked = NearestOpponent(world, me->Position, 300.f) != nullptr;
			context.Board.Set("NextSearch", (float)context.Time + (marked ? Random(context, 1.f, 2.f) : Random(context, 2.f, 3.f)));

			XMFLOAT2 best = current;
			float bestScore = -1.0e9f;
			const float turn = Random(context, 0.f, XM_2PI);
			const float radius = world.Profile.GetOpenRadius * 1.2f;
			for (int ring = 1; ring <= 2; ++ring)
			{
				const float distance = radius * (float)ring / 2.f;
				for (int i = 0; i < 8; ++i)
				{
					const float angle = turn + XM_2PI * (float)i / 8.f;
					const XMFLOAT2 spot = { me->Home.x + distance * std::cos(angle), me->Home.y + distance * std::sin(angle) };
					if (Distance(spot, current) < 150.f || !world.IsPlayable(spot, 200.f))
					{
						continue;
					}
					const float score = ScoreSpot(world, *me, me->Id, spot);
					if (score > bestScore)
					{
						bestScore = score;
						best = spot;
					}
				}
			}
			context.Board.Set("OpenSpot", best);
			context.Board.Set("OpenScore", bestScore);
			return Status::Success;
		}

		Status DartIntoSpace(TickContext& context)
		{
			const World& world = GetWorld(context);
			MoveTo(context, context.Board.Get<XMFLOAT2>("OpenSpot"), world.FriendlySpeed * 1.15f);
			FaceAndLook(context, Flat(world.Ball));
			return Status::Running;
		}

		Status HoldMyPlace(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			// Beginner: nobody moves. In ENDLESS the places move forward with the zone, so walk with them.
			if (world.Endless && me != nullptr)
			{
				MoveTo(context, me->Home, world.FriendlySpeed);
			}
			else
			{
				Stand(context);
			}
			FaceAndLook(context, Flat(world.Ball));
			return Status::Running;
		}

		std::unique_ptr<ai::BehaviorTree> BuildTeammateTree()
		{
			ai::TreeBuilder b("Team-mate");
			b.Selector("Team-mate");
				b.If("Holding the ball?", IsHoldingTheBall);
					b.Action("Wait to pass back", WaitToPassBack);
				b.End();
				b.If("Out of play?", IsOutOfPlay);
					b.Action("Stand still", StandStill);
				b.End();
				b.If("F4: arms crossed?", HasArmsCrossed);
					b.Action("Stand, arms crossed", StandArmsCrossed);
				b.End();
				b.Sequence("Receive");
					b.Condition("The pass is for me?", IsThePassForMe);
					b.Action("Meet the ball", MeetTheBall);
				b.End();
				b.Sequence("F1: shield");
					b.Condition("Defender right behind me?", IsDefenderBehindMe);
					b.Action("Hold him off", HoldHimOff);
				b.End();
				b.Sequence("F3: run one way");
					b.Condition("A runner?", IsRunner);
					b.Action("Run on", RunOneWay);
				b.End();
				b.Sequence("F2: dart about");
					b.Condition("A darter?", IsDarter);
					b.Action("Pick the next spot", PickNextSpot);
					b.Action("Dart into space", DartIntoSpace);
				b.End();
				b.Sequence("Get open");
					b.Condition("Free to move?", CanLookForSpace);
					b.Action("Look for space", LookForSpace);
					b.Action("Move into space", MoveIntoSpace);
				b.End();
				b.Action("Hold my place", HoldMyPlace);
			b.End();
			return b.Build();
		}
	}

	const ai::BehaviorTree& GetOpponentTree()
	{
		// Built once, on first use (thread-safe in C++11 and later); shared by every opponent.
		static const std::unique_ptr<ai::BehaviorTree> tree = BuildOpponentTree();
		return *tree;
	}

	const ai::BehaviorTree& GetTeammateTree()
	{
		static const std::unique_ptr<ai::BehaviorTree> tree = BuildTeammateTree();
		return *tree;
	}

	void ResetAgent(ai::Agent& agent, const ai::BehaviorTree& tree, int index, uint32_t seed, double now)
	{
		agent.SetTree(&tree);
		agent.Random.seed(seed);
		agent.Board.Set(keys::Index, index);
		// First shoulder check soon, at a different moment for each.
		std::uniform_real_distribution<float> first(0.3f, 1.5f);
		agent.Board.Set("NextCheck", (float)now + first(agent.Random));
	}
}
