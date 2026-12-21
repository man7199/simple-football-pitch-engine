#include "game/FootballAi.h"

#include "ai/TreeLibrary.h"
#include "game/BallComponent.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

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
		// (speed already grows with the passes played). From level 3 any opponent the player ignores for
		// long enough sneaks up to steal the ball (E4s do it from level 2, sooner: SneakSettings).
		// An opponent close to a pass's path reacts to it even unseen (he hears the kick, the ball
		// rolling by); further away he has to see it.
		static const AiProfile kProfiles[5] = {
			//  reaction  vision  shoulder  eyes   intercept  get open  sneak after  react unseen
			{ 0.45f, 55.f, 3.0f, 0.0f, 600.f, 250.f, 0.f, 0.f },
			{ 0.35f, 60.f, 2.4f, 0.25f, 650.f, 300.f, 0.f, 250.f },
			{ 0.28f, 70.f, 1.8f, 0.5f, 700.f, 350.f, 3.0f, 300.f },
			{ 0.22f, 80.f, 1.3f, 0.7f, 750.f, 400.f, 2.4f, 350.f },
			{ 0.16f, 90.f, 0.9f, 0.9f, 800.f, 450.f, 1.8f, 400.f },
		};
		// The memory of his man: from level 2 he guesses where his man has gone from the way he saw him
		// moving, a little further ahead on each level. Not far: a guess carried on for long takes him
		// the wrong way when his man cuts back (0.9 s had him running the wrong way half as often again).
		// Glancing back early when unsure is there to try, off by default: in the tests it made the
		// marking worse (more glances, a worse guess, more stops).
		static const float kPredictManFor[5] = { 0.f, 0.15f, 0.25f, 0.35f, 0.4f };
		static const float kGlanceWhenUnsure[5] = { 0.f, 0.f, 0.f, 0.f, 0.f };
		// Markers left behind by a run sprint to get back, harder on the higher levels.
		static const float kCatchUpSprint[5] = { 0.f, 0.1f, 0.2f, 0.3f, 0.35f };
		const int index = std::clamp(level, 0, 4);
		AiProfile profile = kProfiles[index];
		profile.PredictManFor = kPredictManFor[index];
		profile.GlanceWhenUnsure = kGlanceWhenUnsure[index];
		profile.CatchUpSprint = kCatchUpSprint[index];
		return profile;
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
		case EnemyType::Sneak: return "E4 sneaks up";
		case EnemyType::Chaser: return "chaser";
		default: return "plain";
		}
	}

	float TackleSettings::GetWindUp(int level, int levelCount) const
	{
		const float t = levelCount > 1 ? std::clamp((float)(level - 1) / (float)(levelCount - 1), 0.f, 1.f) : 0.f;
		return std::max(WindUp + (WindUpHardest - WindUp) * t, 0.3f);
	}

	CharacterSettings GetDefaultCharacter(bool opponent, int type)
	{
		CharacterSettings character;
		character.Spawn = type != 0;	// plain is what everyone is with characters off
		if (opponent)
		{
			switch ((EnemyType)type)
			{
			case EnemyType::SideTrap: character.ReactionScale = 0.5f; break;	// jumps into the lane the moment the pass goes
			case EnemyType::LaneBlocker: character.ReactionMin = 0.5f; break;	// half a second behind every change
			case EnemyType::Shadow: character.ReactionScale = 0.5f; break;		// quick to react
			default: break;
			}
		}
		return character;
	}

	float GetReactionTime(const CharacterSettings& character, float base)
	{
		return std::max(base * character.ReactionScale, character.ReactionMin);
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
			context.Board.Erase(keys::SlowFrom);
		}

		void Stand(TickContext& context)
		{
			context.Board.Erase(keys::MoveTarget);
			context.Board.Erase(keys::MoveSpeed);
			context.Board.Erase(keys::SlowFrom);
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

		/** The id of the team-mate the agent marks (0: none). */
		uint32_t GetManId(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (me == nullptr || me->MarkedFriend < 0 || me->MarkedFriend >= (int)world.Friends.size())
			{
				return 0;
			}
			return world.Friends[(size_t)me->MarkedFriend].Id;
		}

		/**
		 * Where the agent believes the team-mate it marks is (his place in the layout if never seen). Not
		 * where he was last seen: where he would be now, going the way the sightings showed him going, for
		 * up to AiProfile::PredictManFor (the senses' PredictFor). So a marker keeps following a run he
		 * is not watching instead of stopping at its start, and a sudden cut fools him.
		 */
		bool BelievedMan(TickContext& context, XMFLOAT2& out)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (me == nullptr || me->MarkedFriend < 0 || me->MarkedFriend >= (int)world.Friends.size())
			{
				return false;
			}
			const BotFacts& man = world.Friends[(size_t)me->MarkedFriend];
			if (context.Self.Senses.Find(man.Id) == nullptr)
			{
				out = man.Home;
				return true;
			}
			out = Flat(context.Self.Senses.Guess(man.Id, context.Time));
			// Listening: heard his run change since he last saw him. Where he was told he was, carried on
			// the way he was told he was going (roughly), instead of the guess from the last sighting.
			const ai::KnownStimulus* known = context.Self.Senses.Find(man.Id);
			if (world.Listen.Enabled && me->HeardFriend == me->MarkedFriend && me->HeardTime > known->LastSeenTime)
			{
				const float ahead = std::min((float)(context.Time - me->HeardTime), world.Listen.GuessAhead);
				out = { me->HeardPosition.x + me->HeardVelocity.x * ahead, me->HeardPosition.y + me->HeardVelocity.y * ahead };
				context.Board.Set("HeardAgo", (float)(context.Time - me->HeardTime));
			}
			else
			{
				context.Board.Erase("HeardAgo");
			}
			// A team-mate who looks for space does not leave his area (around his place): nor does the guess.
			// (An F3 runs one way, out of it: his guess goes where he goes.)
			const float area = world.Profile.GetOpenRadius * 1.2f + 100.f;
			const float away = Distance(out, man.Home);
			const FriendType type = (FriendType)man.Type;
			if (world.Profile.PredictManFor > 0.f && away > area && (type == FriendType::Plain || type == FriendType::Darts) && !world.Endless)
			{
				out = { man.Home.x + (out.x - man.Home.x) * area / away, man.Home.y + (out.y - man.Home.y) * area / away };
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

		/** Enemy team rules, one attack at a time: another opponent is sneaking or tackling (last frame). */
		bool IsSomeoneElseAttacking(TickContext& context)
		{
			const World& world = GetWorld(context);
			return world.TeamRulesOn && world.TeamRules.OneAttackAtATime && world.AttackingEnemy >= 0 && world.AttackingEnemy != GetIndex(context);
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
			// A sneak's poke is the sneak's own business (it uses TacklePhase::Steal); one that commits
			// to a tackle has stopped sneaking first.
			if (context.Board.Has(keys::SneakPhase))
			{
				return false;
			}
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (GetTacklePhase(context) != TacklePhase::None)
			{
				if (me != nullptr && me->StandDown && GetTacklePhase(context) == TacklePhase::WindUp)
				{
					// Another went at the same moment: his crouch becomes a fake and rises again now.
					const float t = (float)(context.Time - (double)context.Board.Get<float>("TackleStart"));
					context.Board.Set("TackleFake", true);
					context.Board.Set("TackleWindUp", std::min(context.Board.Get<float>("TackleWindUp", world.Tackles.WindUp), t));
				}
				return true;
			}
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
			const bool chaser = (EnemyType)me->Type == EnemyType::Chaser;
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
			if (chaser)
			{
				// It came all this way for this: always, and never a fake.
				StartTackle(context, false);
				return true;
			}
			if (context.Board.Get<bool>("TackleRolled") || IsSomeoneElseAttacking(context))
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

		// ---- 0b. Sneak up and steal (while the player has the ball, or it is coming back to him) ----

		SneakPhase GetSneakPhase(TickContext& context)
		{
			return (SneakPhase)context.Board.Get<int>(keys::SneakPhase, 0);
		}

		bool IsE4(const BotFacts& me) { return (EnemyType)me.Type == EnemyType::Sneak; }

		/**
		 * Is the player looking at this opponent, as far as it can tell? It has to have seen him just now
		 * (its eyes, a reaction time late), with his view (scan included) within LookedAtAngle of it.
		 * Noted on the board (keys::LookedAtMeAt), so it knows how long he has not looked.
		 */
		bool NoteLookedAt(TickContext& context, const BotFacts& me)
		{
			const World& world = GetWorld(context);
			const ai::KnownStimulus* player = context.Self.Senses.Find(world.PlayerId);
			if (player == nullptr || context.Time - player->LastSeenTime > 0.2)
			{
				return false;
			}
			const float toMe = XMConvertToDegrees(std::atan2(me.Position.y - player->Position.y, me.Position.x - player->Position.x));
			if (std::fabs(WrapDegrees(player->Yaw - toMe)) > world.Sneak.LookedAtAngle)
			{
				return false;
			}
			context.Board.Set(keys::LookedAtMeAt, (float)context.Time);
			return true;
		}

		/** The sneak is over (done, caught, or the moment gone): ready again after the cooldown. */
		void EndSneak(TickContext& context, float cooldown)
		{
			context.Board.Erase(keys::SneakPhase);
			context.Board.Erase(keys::LungeVelocity);
			const TacklePhase tackle = GetTacklePhase(context);
			if (tackle == TacklePhase::Steal || tackle == TacklePhase::Recover)
			{
				SetTacklePhase(context, TacklePhase::None);
			}
			context.Board.Set("SneakReadyAt", (float)context.Time + cooldown);
		}

		float GetSneakCooldown(const World& world, const BotFacts& me)
		{
			return world.Sneak.Cooldown * (IsE4(me) ? world.Sneak.E4CooldownScale : 1.f);
		}

		/**
		 * In a sneak already, or the moment for one: the player has the ball (or it is on its way back
		 * to him), nobody else is sneaking, this opponent is close enough, and, as far as it has seen, he
		 * has not looked at it for SneakAfter seconds (E4: E4After). Counted from the layout: a new
		 * layout is a new picture for the player to scan.
		 */
		bool ShouldSneak(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			const bool inPlay = world.CurrentPhase == Phase::PlayerHasBall || world.CurrentPhase == Phase::Returning;
			if (GetSneakPhase(context) != SneakPhase::None)
			{
				if (me == nullptr || !inPlay || me->StandDown)
				{
					// Out of play, or (enemy team rules) another went at the player at the same moment.
					// He passed (or lost it): the ball is gone from his feet, so is the chance.
					EndSneak(context, me != nullptr ? GetSneakCooldown(world, *me) : world.Sneak.Cooldown);
					return false;
				}
				return true;
			}
			if (me == nullptr)
			{
				return false;
			}
			NoteLookedAt(context, *me);
			if (!inPlay || !world.Sneak.Enabled || (!world.Moving && !world.Endless) || GetTacklePhase(context) != TacklePhase::None)
			{
				return false;
			}
			const XMFLOAT2 player = BelievedPlayer(context);
			const bool forced = world.ForceSneakEnemy == GetIndex(context);
			if (!forced)
			{
				const float after = IsE4(*me) ? world.Sneak.E4After : world.Profile.SneakAfter;
				const float range = world.Sneak.Range * (IsE4(*me) ? world.Sneak.E4RangeScale : 1.f);
				if (after <= 0.f || (world.SneakingEnemy >= 0 && world.SneakingEnemy != GetIndex(context)) || IsSomeoneElseAttacking(context)
					|| context.Time < (double)context.Board.Get<float>("SneakReadyAt", -1.f)
					|| Distance(me->Position, player) > range
					|| context.Time - (double)context.Board.Get<float>(keys::LookedAtMeAt, (float)context.Time) < after)
				{
					return false;
				}
			}
			context.Board.Set(keys::SneakPhase, (int)SneakPhase::Approach);
			return true;
		}

		/** Behind the player, by where (it believes) he looks: the blind spot it creeps into. */
		XMFLOAT2 GetBlindSpot(TickContext& context, float distance)
		{
			const World& world = GetWorld(context);
			const XMFLOAT2 player = BelievedPlayer(context);
			const ai::KnownStimulus* seen = context.Self.Senses.Find(world.PlayerId);
			const float yaw = XMConvertToRadians(seen != nullptr ? seen->Yaw : 0.f);
			return { player.x - std::cos(yaw) * distance, player.y - std::sin(yaw) * distance };
		}

		Status SneakAndSteal(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			const SneakSettings& sneak = world.Sneak;
			if (me == nullptr)
			{
				EndSneak(context, sneak.Cooldown);
				return Status::Failure;
			}
			const XMFLOAT2 player = BelievedPlayer(context);
			const float toPlayer = Distance(me->Position, player);
			switch (GetSneakPhase(context))
			{
			case SneakPhase::Approach:
			{
				if (NoteLookedAt(context, *me))
				{
					if (toPlayer <= sneak.CommitDistance)
					{
						// Caught, but too close to walk away: he goes in anyway, the ordinary tackle (the
						// crouch and the studs warn the player, and he can still dash or pass).
						EndSneak(context, 0.f);
						StartTackle(context, false);
						return Tackle(context);
					}
					if (sneak.KeepGoingWhenCaught)
					{
						// Caught further away: no point hiding any more. He runs straight at the player and
						// tackles when close (with the tell), unless he gives up first.
						context.Board.Set(keys::SneakPhase, (int)SneakPhase::Charge);
						context.Board.Set("ChargeUntil", (float)context.Time + sneak.ChargeTime);
						return SneakAndSteal(context);
					}
					// Caught further away: stop dead and look elsewhere, as if he had never meant it.
					context.Board.Set(keys::SneakPhase, (int)SneakPhase::Freeze);
					context.Board.Set("FreezeUntil", (float)context.Time + sneak.FreezeTime);
					Stand(context);
					return Status::Running;
				}
				if (world.CurrentPhase == Phase::PlayerHasBall && toPlayer <= sneak.PokeFrom)
				{
					// Close enough: the poke, at the ball (in front of the player), the direction fixed now.
					const XMFLOAT2 ball = BelievedBall(context);
					context.Board.Set("PokeDirection", Normalized({ ball.x - me->Position.x, ball.y - me->Position.y }));
					context.Board.Set("PokeStart", (float)context.Time);
					context.Board.Set(keys::SneakPhase, (int)SneakPhase::Poke);
					return SneakAndSteal(context);
				}
				// Creep into the blind spot behind him (it swings round as he turns, so it stays out of
				// his view), then in. While the ball is still on its way back, wait just behind him.
				const float speed = world.EnemySpeed * sneak.SpeedScale * (IsE4(*me) ? sneak.E4SpeedScale : 1.f);
				const XMFLOAT2 spot = GetBlindSpot(context, world.CurrentPhase == Phase::PlayerHasBall ? 0.5f * sneak.PokeFrom : 1.6f * sneak.PokeFrom);
				MoveTo(context, spot, speed);
				context.Board.Set(keys::FaceTarget, player);
				return Status::Running;
			}
			case SneakPhase::Charge:
			{
				if (world.CurrentPhase == Phase::PlayerHasBall && toPlayer <= sneak.CommitDistance)
				{
					// Close enough: the ordinary tackle, crouch first, so the player can still dash or pass.
					EndSneak(context, 0.f);
					StartTackle(context, false);
					return Tackle(context);
				}
				const float range = sneak.Range * (IsE4(*me) ? sneak.E4RangeScale : 1.f) * 1.5f;
				if (context.Time >= (double)context.Board.Get<float>("ChargeUntil") || toPlayer > range)
				{
					// Out-run, or too long: back to his man, ready again after the cooldown.
					EndSneak(context, GetSneakCooldown(world, *me));
					return Status::Failure;
				}
				// Straight at where the player is going.
				const XMFLOAT2 ahead = Flat(context.Self.Senses.Predict(world.PlayerId, context.Time, 0.3f));
				const float speed = world.EnemySpeed * sneak.ChargeSpeedScale * (IsE4(*me) ? sneak.E4SpeedScale : 1.f);
				MoveTo(context, ahead, speed);
				context.Board.Set(keys::FaceTarget, player);
				return Status::Running;
			}
			case SneakPhase::Freeze:
			{
				Stand(context);
				if (context.Time >= (double)context.Board.Get<float>("FreezeUntil"))
				{
					EndSneak(context, GetSneakCooldown(world, *me));
					return Status::Success;
				}
				return Status::Running;
			}
			case SneakPhase::Poke:
			{
				const float t = (float)(context.Time - (double)context.Board.Get<float>("PokeStart"));
				const XMFLOAT2 direction = context.Board.Get<XMFLOAT2>("PokeDirection");
				if (t < sneak.PokeTime)
				{
					SetTacklePhase(context, TacklePhase::Steal);
					const float speed = sneak.PokeDistance / std::max(sneak.PokeTime, 0.05f);
					context.Board.Set(keys::LungeVelocity, XMFLOAT2{ direction.x * speed, direction.y * speed });
					Stand(context);
					context.Board.Set(keys::FaceTarget, XMFLOAT2{ me->Position.x + direction.x * 100.f, me->Position.y + direction.y * 100.f });
					SetHeldPose(context, HeldPose::Lunge);
					return Status::Running;
				}
				context.Board.Erase(keys::LungeVelocity);
				if (t < sneak.PokeTime + sneak.Recovery)
				{
					SetTacklePhase(context, TacklePhase::Recover);
					Stand(context);
					return Status::Running;
				}
				EndSneak(context, GetSneakCooldown(world, *me));
				return Status::Success;
			}
			default:
				EndSneak(context, sneak.Cooldown);
				return Status::Failure;
			}
		}

		bool IsSneaking(TickContext& context)
		{
			return GetSneakPhase(context) != SneakPhase::None;
		}

		/** Its eyes while sneaking: on the player, or, caught, anywhere but (his man): nothing to see here. */
		Status SneakingEyes(TickContext& context)
		{
			XMFLOAT2 man;
			if (GetSneakPhase(context) == SneakPhase::Freeze && BelievedMan(context, man))
			{
				context.Board.Set(keys::LookTarget, man);
			}
			else
			{
				context.Board.Set(keys::LookTarget, BelievedPlayer(context));
			}
			return Status::Running;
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
		 * Close to the path of the player's pass, it knows the pass is on, seen or not: it hears the kick
		 * and the ball rolling by. A reaction time after the kick, and only within ReactUnseenWithin of
		 * where the ball will go (the truth: it is right there). Further away, only its eyes count.
		 */
		bool HearsPassComing(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (me == nullptr || world.CurrentPhase != Phase::BallInPlay || !world.Moving || world.Profile.ReactUnseenWithin <= 0.f
				|| world.PhaseTime < context.Self.Senses.Settings.ReactionTime)
			{
				return false;
			}
			return Distance(me->Position, world.PointOnBallPath(me->Position)) <= world.Profile.ReactUnseenWithin;
		}

		/** The kick time of the pass in play (the start of BallInPlay). */
		float GetKickTime(const World& world)
		{
			return (float)(world.Time - (double)world.PhaseTime);
		}

		/**
		 * Seen the pass, or close enough to its path to react unseen. Reacting unseen is written down
		 * (HeardPassAt): the referee lets only those cut a pass out that they did not see.
		 */
		bool HasSeenOrHeardPassComing(TickContext& context)
		{
			if (HasSeenPassComing(context))
			{
				return true;
			}
			if (!HearsPassComing(context))
			{
				return false;
			}
			context.Board.Set(keys::HeardPassAt, GetKickTime(GetWorld(context)));
			return true;
		}

		/** Where it believes the ball is, or, reacting to a pass it has not seen yet, where it is. */
		XMFLOAT2 BallToWatch(TickContext& context)
		{
			if (!HasSeenBallMoving(context) && HearsPassComing(context))
			{
				return Flat(GetWorld(context).Ball);
			}
			return BelievedBall(context);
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
			// From what it saw; reacting to a pass it has not seen (yet: it turns to look), from the
			// ball as it is.
			const bool seen = HasSeenBallMoving(context);
			if (me == nullptr || (!seen && !HearsPassComing(context)))
			{
				return Status::Failure;
			}
			const XMFLOAT2 from = seen ? Flat(context.Self.Senses.Predict(world.BallId, context.Time, 0.6f)) : Flat(world.Ball);
			const XMFLOAT2 velocity = seen ? XMFLOAT2{ ball->Velocity.x, ball->Velocity.y } : XMFLOAT2{ world.BallVelocity.x, world.BallVelocity.y };
			const float speed = std::hypot(velocity.x, velocity.y);
			if (speed < 1.f)
			{
				return Status::Failure;
			}
			const XMFLOAT2 direction = { velocity.x / speed, velocity.y / speed };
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
			FaceAndLook(context, BallToWatch(context));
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

			// E3: the passer starts charging a kick: he steps out into the lane at once (no reaction time:
			// he is waiting for it) and stays there a moment after the charge ends.
			const BotFacts* me = GetMe(context);
			if (me != nullptr && (EnemyType)me->Type == EnemyType::Shadow && GetWorld(context).PlayerCharging)
			{
				context.Board.Set("StepOutUntil", (float)context.Time + 1.5f);
			}
			return Status::Success;
		}

		/**
		 * A marker left behind by his man's run sprints to get back: nothing within 1.5 m of his spot, up
		 * to (1 + CatchUpSprint) x from 4.5 m off it.
		 */
		float CatchUpScale(TickContext& context, const XMFLOAT2& spot)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (me == nullptr || world.Profile.CatchUpSprint <= 0.f)
			{
				return 1.f;
			}
			const AiProfile& profile = world.Profile;
			const float behind = std::clamp((Distance(me->Position, spot) - profile.CatchUpFrom) / std::max(profile.CatchUpFull - profile.CatchUpFrom, 1.f), 0.f, 1.f);
			return 1.f + world.Profile.CatchUpSprint * behind;
		}

		/** Marking: starts slowing down at least the level's SlowFrom off his spot (after MoveTo). */
		void SlowDownNearSpot(TickContext& context)
		{
			const float from = GetWorld(context).Profile.SlowFrom;
			if (from > 0.f)
			{
				context.Board.Set(keys::SlowFrom, from);
			}
		}

		/** Enemy team rules: switched men on a crossing run; holds until his new man comes near (and free to move). */
		bool IsToldToHold(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			const bool told = me != nullptr && me->Hold && world.CurrentPhase == Phase::PlayerHasBall && IsFreeToMove(context);
			if (!told)
			{
				context.Board.Erase("Holding");
			}
			return told;
		}

		/** Stands where he was when the marks switched, turned to the new man coming his way. */
		Status HoldForSwitch(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (me == nullptr || !me->Hold)
			{
				return Status::Failure;
			}
			context.Board.Set("Holding", true);
			MoveTo(context, me->HoldSpot, world.EnemySpeed);
			XMFLOAT2 man;
			context.Board.Set(keys::FaceTarget, BelievedMan(context, man) ? man : BelievedBall(context));
			return Status::Running;
		}

		/** Enemy team rules: one of his team is away attacking, so he has a gap to cover (and is free to move). */
		bool IsToldToCover(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			const bool told = me != nullptr && me->CoverFriend >= 0 && me->CoverFriend < (int)world.Friends.size()
				&& world.CurrentPhase == Phase::PlayerHasBall && IsFreeToMove(context);
			if (!told)
			{
				context.Board.Erase("Covering");
			}
			return told;
		}

		/**
		 * Covers his gap: stands on the spot the team worked out (Cover the gaps), eyes on the ball,
		 * glancing at his own man and the team-mate he leans towards in turn.
		 */
		Status CoverTheFreeMan(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMe(context);
			if (me == nullptr || me->CoverFriend < 0)
			{
				return Status::Failure;
			}
			// The team gave him his gap and the spot in it (team talk: where everyone is).
			const XMFLOAT2 spot = me->CoverSpot;
			context.Board.Set("Covering", me->CoverFriend);
			context.Board.Set("MarkSpot", spot);
			MoveTo(context, spot, world.EnemySpeed * CatchUpScale(context, spot));
			SlowDownNearSpot(context);
			context.Board.Set(keys::FaceTarget, BelievedBall(context));
			return Status::Running;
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
			// not creep: he waits behind his man until the passer starts charging a kick.
			const EnemyType type = (EnemyType)me->Type;
			float read = world.Profile.ReadTheEyes * context.Board.Get<float>("EyesOnMyMan");
			if (type == EnemyType::SideTrap || type == EnemyType::Shadow)
			{
				read = 0.f;
			}
			float speedScale = 1.f + 0.3f * read;
			if (type == EnemyType::Shadow && context.Time < (double)context.Board.Get<float>("StepOutUntil", -1.f))
			{
				// A kick coming: out from behind his man, straight onto the lane.
				distance = world.TightMarkDistance;
				side = 0.f;
				speedScale = 1.6f;
			}
			side *= 1.f - read;
			distance *= 1.f - 0.3f * read;
			const XMFLOAT2 spot = GetMarkSpot(context, man, distance, side);
			context.Board.Set("MarkSpot", spot);
			MoveTo(context, spot, world.EnemySpeed * speedScale * CatchUpScale(context, spot));
			SlowDownNearSpot(context);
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

		/** Seconds after a glance before being unsure can start another. */
		constexpr float kMinGlanceGap = 0.5f;
		/** Seconds a glance may run over its time to read his man's run. */
		constexpr float kMaxGlanceExtra = 0.4f;

		/** Seconds into a glance by when the head has got there; not seen him by then: he searches. */
		constexpr float kHeadArrives = 0.25f;
		/** Searching: degrees either side of where he thought his man was, and seconds each way. */
		constexpr float kSearchAngle = 70.f;
		constexpr float kSearchSwing = 0.25f;

		/** His man's sightings in this glance. */
		int CountManSightingsInGlance(TickContext& context)
		{
			const uint32_t glancedAt = (uint32_t)context.Board.Get<int>("GlanceAt", 0);
			const ai::KnownStimulus* known = context.Self.Senses.Find(glancedAt != 0 ? glancedAt : GetManId(context));
			if (known == nullptr)
			{
				return 0;
			}
			const double start = (double)context.Board.Get<float>("GlanceStart");
			int sightings = 0;
			for (int i = 0; i < known->TrailCount; ++i)
			{
				sightings += known->Trail[(size_t)i].Time >= start - 1e-3 ? 1 : 0;
			}
			return sightings;
		}

		/** In this glance, has he seen his man long enough to tell which way he is going (two sightings)? */
		bool HasReadMyMan(TickContext& context) { return CountManSightingsInGlance(context) >= 2; }

		bool IsTimeToCheckShoulder(TickContext& context)
		{
			// Not while it can see a pass travelling: then the ball is all that matters. Judged from its
			// own eyes: a defender who is looking over his shoulder when the pass is struck does not
			// know it is on its way, finishes his glance, and only reacts once he has turned back and
			// seen it. That is the moment a scanning passer can use.
			// Nor once it knows of a pass close by without having seen it: it turns to the ball.
			// For the debugger: how far his man could be from where he last saw him.
			const World& world = GetWorld(context);
			const uint32_t man = GetManId(context);
			const float unsure = man != 0 ? context.Self.Senses.GetUncertainty(man, context.Time) : 0.f;
			context.Board.Set("ManUnsure", std::min(unsure, 99999.f));
			if (HasSeenBallMoving(context) || HearsPassComing(context) || GetTacklePhase(context) != TacklePhase::None || IsSneaking(context))
			{
				return false;
			}
			if (context.Board.Get<bool>("Glancing") || context.Time >= (double)context.Board.Get<float>("NextCheck"))
			{
				return true;
			}
			// Unsure: his man was running, he has not looked for a while, he could be anywhere by now. Not
			// straight after a glance, so the head does not flick back and forth.
			return world.Profile.GlanceWhenUnsure > 0.f && unsure > world.Profile.GlanceWhenUnsure
				&& context.Time >= (double)context.Board.Get<float>("GlanceEnded", -1.0e9f) + kMinGlanceGap;
		}

		Status GlanceAtMyMan(TickContext& context)
		{
			const World& world = GetWorld(context);
			if (context.IsFirstTick())
			{
				context.Board.Set("GlanceTime", Random(context, world.Profile.GlanceMin, std::max(world.Profile.GlanceMax, world.Profile.GlanceMin)));
				context.Board.Set("Glancing", true);
				// Why (for the debugger): 1 on the clock, 2 unsure where his man has gone.
				context.Board.Set("GlanceWhy", context.Time >= (double)context.Board.Get<float>("NextCheck") ? 1 : 2);
				context.Board.Set("GlanceStart", (float)context.Time);
				// Covering a free man too: every other glance is at him.
				const BotFacts* me = GetMe(context);
				const bool atFree = me != nullptr && me->CoverFriend >= 0 && me->CoverFriend < (int)world.Friends.size()
					&& !context.Board.Get<bool>("GlancedAtFree");
				context.Board.Set("GlancedAtFree", atFree);
				context.Board.Set("GlanceAt", atFree ? (int)world.Friends[(size_t)me->CoverFriend].Id : 0);
			}
			XMFLOAT2 man;
			const int glanceAt = context.Board.Get<int>("GlanceAt", 0);
			if (glanceAt != 0)
			{
				// The free man he covers: where he believes he is.
				if (!Believed(context, (uint32_t)glanceAt, man))
				{
					const BotFacts* me = GetMe(context);
					man = me != nullptr && me->CoverFriend >= 0 ? world.Friends[(size_t)me->CoverFriend].Home : Flat(world.Ball);
				}
				context.Board.Set(keys::LookTarget, man);
			}
			else if (BelievedMan(context, man))
			{
				const BotFacts* me = GetMe(context);
				const float searching = context.GetTimeInAction() - kHeadArrives;
				if (world.Profile.PredictManFor > 0.f && me != nullptr && searching > 0.f && CountManSightingsInGlance(context) == 0)
				{
					// Not where he thought: he looks either side of it, as you would.
					const float side = ((int)(searching / kSearchSwing) % 2 == 0 ? 1.f : -1.f) * kSearchAngle;
					const float yaw = std::atan2(man.y - me->Position.y, man.x - me->Position.x) + XMConvertToRadians(side);
					const float distance = std::max(Distance(me->Position, man), 300.f);
					man = { me->Position.x + std::cos(yaw) * distance, me->Position.y + std::sin(yaw) * distance };
					context.Board.Set("Searching", true);
				}
				else
				{
					context.Board.Erase("Searching");
				}
				context.Board.Set(keys::LookTarget, man);
			}
			if (context.GetTimeInAction() < context.Board.Get<float>("GlanceTime"))
			{
				return Status::Running;
			}
			// With a memory he looks until he has read his man's run (two sightings in this glance: a
			// direction), not just until the time is up: a glance that only catches him for an instant
			// shows where he is, not where he is going. A little longer at most.
			if (world.Profile.PredictManFor > 0.f && !HasReadMyMan(context)
				&& context.GetTimeInAction() < context.Board.Get<float>("GlanceTime") + kMaxGlanceExtra)
			{
				return Status::Running;
			}
			const float interval = world.Profile.ShoulderCheckInterval * Random(context, 0.7f, 1.3f);
			context.Board.Set("NextCheck", (float)context.Time + interval);
			context.Board.Set("Glancing", false);
			context.Board.Set("GlanceEnded", (float)context.Time);
			context.Board.Erase("Searching");
			context.Board.Erase("GlanceAt");
			return Status::Success;
		}

		Status WatchTheBall(TickContext& context)
		{
			context.Board.Set(keys::LookTarget, BallToWatch(context));
			return Status::Running;
		}

		// ---- The ENDLESS chaser (his own tree: BuildChaserTree) ----

		/** Runs at where (it believes) the player will be in a moment, eyes on him. */
		Status RunHimDown(TickContext& context)
		{
			const World& world = GetWorld(context);
			if (world.CurrentPhase == Phase::Idle || world.CurrentPhase == Phase::GameOver)
			{
				Stand(context);
				return Status::Running;
			}
			const XMFLOAT2 target = Flat(context.Self.Senses.Predict(world.PlayerId, context.Time, 0.3f));
			const bool known = context.Self.Senses.Find(world.PlayerId) != nullptr;
			MoveTo(context, known ? target : world.Player, world.Chaser.Speed);
			FaceAndLook(context, BelievedPlayer(context));
			return Status::Running;
		}

		/**
		 * The ENDLESS chaser: a role of its own, not a defender. He marks nobody, never checks his
		 * shoulder and never cuts out a pass: he runs the player down from behind and tackles (with
		 * the same crouch tell as everyone else). A tree of his own keeps the opponent tree about
		 * defending only; the Game Manager hands it to him when he spawns.
		 */
		std::unique_ptr<ai::BehaviorTree> BuildChaserTree(const ai::NodeLibrary& library)
		{
			ai::TreeBuilder b(kChaserTree, &library);
			b.Selector("Chaser");
				b.Sequence("Tackle");
					b.Condition("Close enough, he has the ball (or in one)?", "ShouldTackle");
					b.Action("Crouch, lunge, recover", "Tackle");
				b.End();
				b.Action("Run him down", "RunHimDown");
			b.End();
			return b.Build();
		}

		std::unique_ptr<ai::BehaviorTree> BuildOpponentTree(const ai::NodeLibrary& library)
		{
			ai::TreeBuilder b(kOpponentTree, &library);
			b.Selector("Opponent");
				b.If("Not defending (holding the ball, no man, out of play)", "IsNotDefending");
					b.Action("Stand, watch the player", "StandAndWatchPlayer");
				b.End();
				b.Parallel("Defend");
					b.Selector("Decide");
						b.Sequence("Tackle");
							b.Condition("Moment to tackle (or in one)?", "ShouldTackle");
							b.Action("Crouch, lunge, recover", "Tackle");
						b.End();
						b.Sequence("Sneak up and steal");
							b.Condition("Not looked at for a while (or sneaking)?", "ShouldSneak");
							b.Action("Creep up behind, poke it away", "SneakAndSteal");
						b.End();
						b.Sequence("Cut out the pass");
							b.Condition("Seen a pass coming (or close to it)?", "HasSeenOrHeardPassComing");
							b.Action("Find where to cut it", "FindInterceptPoint");
							b.Action("Sprint to the ball's path", "SprintToBallPath");
						b.End();
						b.Sequence("Close down");
							b.Condition("My man has just passed?", "HasMyManJustPassed");
							b.Action("Close him down", "CloseDown");
						b.End();
						b.Sequence("Hold for the switch (team)");
							b.Condition("Told to hold?", "IsToldToHold");
							b.Action("Hold my ground", "HoldForSwitch");
						b.End();
						b.Sequence("Cover a gap (team)");
							b.Condition("Told to cover a gap?", "IsToldToCover");
							b.Action("Read the passer's eyes", "ReadThePassersEyes");
							b.Action("Stand in the gap", "CoverTheFreeMan");
						b.End();
						b.Sequence("Mark the lane");
							b.Condition("Free to move?", "IsFreeToMove");
							b.Action("Read the passer's eyes", "ReadThePassersEyes");
							b.Action("Hold the passing lane", "HoldThePassingLane");
						b.End();
						b.Action("Hold position", "HoldPosition");
					b.End();
					b.Selector("Eyes");
						b.Sequence("Sneaking");
							b.Condition("Sneaking?", "IsSneaking");
							b.Action("Eyes on the player (caught: look away)", "SneakingEyes");
						b.End();
						b.Sequence("Check my shoulder");
							b.Condition("Time to look?", "IsTimeToCheckShoulder");
							b.Action("Glance at my man", "GlanceAtMyMan");
						b.End();
						b.Action("Watch the ball", "WatchTheBall");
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
			// With cuts on he changes his mind only for a clearly better spot: the moment to move is when
			// his marker looks away (ShouldCut), not whenever the numbers shift a little.
			const float keep = world.Cuts.Enabled ? 150.f : 40.f;
			float bestScore = ScoreSpot(world, *me, me->Id, best) + (hasSpot ? keep : 0.f);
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

		/** An F4 wakes up WakeAfterMin..Max after the layout (the board is cleared at every layout). */
		bool IsAwakeF4(TickContext& context)
		{
			const World& world = GetWorld(context);
			const ArmsCrossedSettings& f4 = world.ArmsCrossed;
			if (GetFriendType(context) != FriendType::ArmsCrossed || !f4.WakesUp || !(world.Moving || world.Endless))
			{
				return false;
			}
			if (!context.Board.Has("WakeAt"))
			{
				const float low = std::min(f4.WakeAfterMin, f4.WakeAfterMax);
				context.Board.Set("WakeAt", (float)context.Time + Random(context, low, std::max(f4.WakeAfterMax, low)));
			}
			return context.Time >= (double)context.Board.Get<float>("WakeAt");
		}

		bool HasArmsCrossed(TickContext& context)
		{
			return GetFriendType(context) == FriendType::ArmsCrossed && !IsAwakeF4(context);
		}

		/**
		 * How empty the space is that way: the point LookAhead away, judged by its distance to the
		 * nearest of the three opponents closest to him (the further, the emptier). Off the playable
		 * ground (the area, the corridor, the zone) scores very badly.
		 */
		float ScoreRunDirection(const World& world, const BotFacts& me, const BotFacts* const* closest, int count, float angle)
		{
			const XMFLOAT2 point = { me.Position.x + std::cos(angle) * world.ArmsCrossed.LookAhead, me.Position.y + std::sin(angle) * world.ArmsCrossed.LookAhead };
			float nearest = 1.0e9f;
			for (int i = 0; i < count; ++i)
			{
				nearest = std::min(nearest, Distance(closest[i]->Position, point));
			}
			if (!world.IsPlayable(point, 200.f))
			{
				nearest -= 100000.f;
			}
			return nearest;
		}

		/** Woken up: hands up, calling for it, running into the emptiest space round him. */
		Status RunIntoSpaceHandsUp(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			if (me == nullptr)
			{
				return Status::Failure;
			}
			// The three opponents closest to him, as they are (team-mates see the pitch as it is, like
			// the rest of their choices).
			std::vector<std::pair<float, const BotFacts*>> byDistance;
			for (const BotFacts& enemy : world.Enemies)
			{
				if (enemy.Active)
				{
					byDistance.push_back({ Distance(enemy.Position, me->Position), &enemy });
				}
			}
			const int count = std::min((int)byDistance.size(), 3);
			std::partial_sort(byDistance.begin(), byDistance.begin() + count, byDistance.end(),
				[](const std::pair<float, const BotFacts*>& a, const std::pair<float, const BotFacts*>& b) { return a.first < b.first; });
			const BotFacts* closest[3] = {};
			for (int i = 0; i < count; ++i)
			{
				closest[i] = byDistance[(size_t)i].second;
			}

			if (!context.Board.Has("RunAngle") || context.Time >= (double)context.Board.Get<float>("NextRepick"))
			{
				context.Board.Set("NextRepick", (float)context.Time + world.ArmsCrossed.Repick);
				const bool has = context.Board.Has("RunAngle");
				float bestAngle = has ? context.Board.Get<float>("RunAngle") : 0.f;
				float bestScore = has && count > 0 ? ScoreRunDirection(world, *me, closest, count, bestAngle) + 50.f : -1.0e9f;
				const float turn = Random(context, 0.f, XM_2PI / 16.f);
				for (int i = 0; i < 16 && count > 0; ++i)
				{
					const float angle = turn + XM_2PI * (float)i / 16.f;
					const float score = ScoreRunDirection(world, *me, closest, count, angle);
					if (score > bestScore)
					{
						bestScore = score;
						bestAngle = angle;
					}
				}
				context.Board.Set("RunAngle", bestAngle);
			}
			const float angle = context.Board.Get<float>("RunAngle");
			const XMFLOAT2 target = { me->Position.x + std::cos(angle) * world.ArmsCrossed.LookAhead, me->Position.y + std::sin(angle) * world.ArmsCrossed.LookAhead };
			MoveTo(context, target, world.FriendlySpeed * world.ArmsCrossed.RunSpeedScale);
			context.Board.Set(keys::FaceTarget, target);
			context.Board.Set(keys::LookTarget, world.Player);
			SetHeldPose(context, HeldPose::HandsUp);
			return Status::Running;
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
			// Keep the defender directly behind, just touching: stand on the line from him to the passer,
			// facing the passer, arms out to feel where he is (and to keep him there). The bots are solid
			// (GameManager::SeparateBots), so he has to go round, and the shield stands its ground.
			const World& world = GetWorld(context);
			const XMFLOAT2 enemy = context.Board.Get<XMFLOAT2>("ShieldFrom");
			const XMFLOAT2 toPlayer = Normalized({ world.Player.x - enemy.x, world.Player.y - enemy.y });
			const XMFLOAT2 spot = { enemy.x + toPlayer.x * 100.f, enemy.y + toPlayer.y * 100.f };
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

		// ---- Cuts: the marker looks away, he runs into space ----

		/** Seconds after his reaction time in which a look away still sends him (busy longer: missed). */
		constexpr float kCutNoticeWindow = 0.1f;
		/** With cuts, seconds an F2 runs at a spot he cannot reach before he picks another. */
		constexpr float kDartGiveUp = 4.f;

		/** The opponent marking this team-mate, if he is close enough to matter (Cuts > marker within). */
		const BotFacts* FindMyMarker(const World& world, int myIndex, const XMFLOAT2& me)
		{
			for (const BotFacts& enemy : world.Enemies)
			{
				if (enemy.Active && enemy.MarkedFriend == myIndex && Distance(enemy.Position, me) <= world.Cuts.MarkerWithin)
				{
					return &enemy;
				}
			}
			return nullptr;
		}

		/** Is that opponent looking at the point: in his eyes' cone (the level's) and range? */
		bool IsLookingAt(const World& world, const BotFacts& enemy, const XMFLOAT2& point)
		{
			const float toPoint = XMConvertToDegrees(std::atan2(point.y - enemy.Position.y, point.x - enemy.Position.x));
			return Distance(enemy.Position, point) <= world.Profile.VisionRange
				&& std::fabs(WrapDegrees(enemy.LookYaw - toPoint)) <= world.Profile.VisionHalfAngle;
		}

		/**
		 * His marker had his eyes on him (MinWatched at least) and has just looked away: after his own
		 * reaction time, he goes. One cut per look; true until the cut is over. Plain team-mates and F2s,
		 * while the player has the ball. Notes for the debugger whether the marker is watching him now.
		 */
		bool ShouldCut(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			const FriendType type = GetFriendType(context);
			if (!world.Cuts.Enabled || me == nullptr || world.CurrentPhase != Phase::PlayerHasBall
				|| !((type == FriendType::Plain && world.Moving) || (type == FriendType::Darts && CanMoveAbout(context))))
			{
				// Not now: and a look from before (another phase) must not send him later.
				context.Board.Erase("Cutting");
				context.Board.Erase("MarkerWatching");
				context.Board.Erase("WatchedUntil");
				return false;
			}
			const BotFacts* marker = FindMyMarker(world, GetIndex(context), me->Position);
			const bool watching = marker != nullptr && IsLookingAt(world, *marker, me->Position);
			const float now = (float)context.Time;
			if (watching)
			{
				if (!context.Board.Get<bool>("MarkerWatching"))
				{
					context.Board.Set("WatchedSince", now);
				}
				context.Board.Set("WatchedUntil", now);
			}
			context.Board.Set("MarkerWatching", watching);
			if (context.Board.Get<bool>("Cutting"))
			{
				return true;
			}
			if (watching || !context.Board.Has("WatchedUntil"))
			{
				return false;
			}
			const float until = context.Board.Get<float>("WatchedUntil");
			if (until - context.Board.Get<float>("WatchedSince") < world.Cuts.MinWatched || until <= context.Board.Get<float>("CutFor", -1.0e9f))
			{
				return false;
			}
			const float reaction = context.Self.Senses.Settings.ReactionTime;
			if (now - until < reaction || now - context.Board.Get<float>("CutStart", -1.0e9f) < world.Cuts.Cooldown)
			{
				return false;	// not yet, or he has only just made a run (that look goes by)
			}
			context.Board.Set("CutFor", until);
			if (now - until > reaction + kCutNoticeWindow)
			{
				return false;	// long gone (he was doing something else): that look is spent
			}
			context.Board.Set("Cutting", true);
			context.Board.Set("CutStart", now);
			context.Board.Set("CutCount", context.Board.Get<int>("CutCount", 0) + 1);
			return true;
		}

		/** Once per cut: the most open spot around his place, away from his marker and out of his eyes. */
		Status PickCutSpot(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			if (me == nullptr)
			{
				return Status::Failure;
			}
			const float start = context.Board.Get<float>("CutStart");
			if (context.Board.Get<float>("CutPickedFor", -1.0e9f) == start)
			{
				return Status::Success;
			}
			context.Board.Set("CutPickedFor", start);
			const BotFacts* marker = FindMyMarker(world, GetIndex(context), me->Position);
			XMFLOAT2 best = context.Board.Has("OpenSpot") ? context.Board.Get<XMFLOAT2>("OpenSpot") : me->Position;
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
					if (Distance(spot, me->Position) < 150.f || !world.IsPlayable(spot, 200.f))
					{
						continue;
					}
					float score = ScoreSpot(world, *me, me->Id, spot);
					if (marker != nullptr)
					{
						score += world.Cuts.AwayFromMarker * std::min(Distance(marker->Position, spot), 600.f);
						score -= IsLookingAt(world, *marker, spot) ? 200.f : 0.f;	// still in his eyes
					}
					if (score > bestScore)
					{
						bestScore = score;
						best = spot;
					}
				}
			}
			context.Board.Set("OpenSpot", best);
			context.Board.Set("OpenScore", bestScore);
			context.Board.Set("NextSearch", (float)context.Time + world.Cuts.MaxTime + 1.f);
			return Status::Success;
		}

		/** Sprints to the spot; the cut is over there (or after Cuts > max time). */
		Status CutIntoSpace(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			if (me == nullptr)
			{
				return Status::Failure;
			}
			const XMFLOAT2 spot = context.Board.Get<XMFLOAT2>("OpenSpot");
			MoveTo(context, spot, world.FriendlySpeed * world.Cuts.SpeedScale);
			FaceAndLook(context, Flat(world.Ball));
			if (Distance(me->Position, spot) < 60.f || context.Time - (double)context.Board.Get<float>("CutStart") > (double)world.Cuts.MaxTime)
			{
				context.Board.Erase("Cutting");
				return Status::Success;
			}
			return Status::Running;
		}

		// ---- Crossing runs (CrossSettings: the Game Manager pairs them up and ends the run) ----

		bool IsToldToCross(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			const bool told = me != nullptr && me->CrossWith >= 0 && world.CurrentPhase == Phase::PlayerHasBall;
			if (!told)
			{
				context.Board.Erase("Crossing");
			}
			return told;
		}

		/** Runs the way he was given (towards the other one, past his right): they cross. Eyes on the ball. */
		Status CrossRun(TickContext& context)
		{
			const World& world = GetWorld(context);
			const BotFacts* me = GetMeFriend(context);
			if (me == nullptr || me->CrossWith < 0)
			{
				return Status::Failure;
			}
			if (context.IsFirstTick())
			{
				context.Board.Erase("Cutting");	// a cut under way is given up
			}
			context.Board.Set("Crossing", me->CrossWith);
			// Always 4 m ahead, so he never eases off as if arriving: he keeps going until the run is over.
			MoveTo(context, { me->Position.x + me->CrossDirection.x * 400.f, me->Position.y + me->CrossDirection.y * 400.f }, world.FriendlySpeed * world.Cross.SpeedScale);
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
			if (world.Cuts.Enabled)
			{
				// With cuts: no change of mind half way. There, he goes again at once, unless his marker
				// is watching him: then he waits for him to look away (ShouldCut sends him).
				if (hasSpot && arrived && context.Board.Get<bool>("MarkerWatching"))
				{
					return Status::Success;
				}
				// There: a breath before the next dart (a man always on the move is never worth passing to).
				if (hasSpot && arrived)
				{
					if (!context.Board.Get<bool>("AtSpot"))
					{
						context.Board.Set("AtSpot", true);
						context.Board.Set("GoAgainAt", (float)context.Time + Random(context, world.Cuts.WaitAtSpotMin, world.Cuts.WaitAtSpotMax));
					}
					if (context.Time < (double)context.Board.Get<float>("GoAgainAt"))
					{
						return Status::Success;
					}
				}
				context.Board.Erase("AtSpot");
				context.Board.Set("NextSearch", (float)context.Time + kDartGiveUp);
			}
			else
			{
				const bool marked = NearestOpponent(world, me->Position, 300.f) != nullptr;
				context.Board.Set("NextSearch", (float)context.Time + (marked ? Random(context, 1.f, 2.f) : Random(context, 2.f, 3.f)));
			}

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

		std::unique_ptr<ai::BehaviorTree> BuildTeammateTree(const ai::NodeLibrary& library)
		{
			ai::TreeBuilder b(kTeammateTree, &library);
			b.Selector("Team-mate");
				b.If("Holding the ball?", "IsHoldingTheBall");
					b.Action("Wait to pass back", "WaitToPassBack");
				b.End();
				b.If("Out of play?", "IsOutOfPlay");
					b.Action("Stand still", "StandStill");
				b.End();
				b.If("F4: arms crossed?", "HasArmsCrossed");
					b.Action("Stand, arms crossed", "StandArmsCrossed");
				b.End();
				b.Sequence("Receive");
					b.Condition("The pass is for me?", "IsThePassForMe");
					b.Action("Meet the ball", "MeetTheBall");
				b.End();
				b.Sequence("F4: woken up");
					b.Condition("Awake (after his wait)?", "IsAwakeF4");
					b.Action("Hands up, run into space", "RunIntoSpaceHandsUp");
				b.End();
				b.Sequence("Cross with a team-mate");
					b.Condition("Told to cross?", "IsToldToCross");
					b.Action("Run on past him", "CrossRun");
				b.End();
				b.Sequence("F1: shield");
					b.Condition("Defender right behind me?", "IsDefenderBehindMe");
					b.Action("Hold him off", "HoldHimOff");
				b.End();
				b.Sequence("F3: run one way");
					b.Condition("A runner?", "IsRunner");
					b.Action("Run on", "RunOneWay");
				b.End();
				b.Sequence("Cut: his marker looks away");
					b.Condition("Was watched, now he looks away?", "ShouldCut");
					b.Action("Pick space away from him", "PickCutSpot");
					b.Action("Sprint into it", "CutIntoSpace");
				b.End();
				b.Sequence("F2: dart about");
					b.Condition("A darter?", "IsDarter");
					b.Action("Pick the next spot", "PickNextSpot");
					b.Action("Dart into space", "DartIntoSpace");
				b.End();
				b.Sequence("Get open");
					b.Condition("Free to move?", "CanLookForSpace");
					b.Action("Look for space", "LookForSpace");
					b.Action("Move into space", "MoveIntoSpace");
				b.End();
				b.Action("Hold my place", "HoldMyPlace");
			b.End();
			return b.Build();
		}

		/**
		 * Every condition and action, by the name tree files and the editor use. The prefix says whose
		 * world the function reads: an opponent's function in the team-mate tree builds, but makes no
		 * sense (it asks about the man he marks, and he has none).
		 */
		void RegisterNodeFunctions(ai::NodeLibrary& nodes)
		{
			// Opponents
			nodes.AddCondition("IsNotDefending", IsNotDefending, "Opponent: not defending (holds the ball, has no man, or the game is not on).");
			nodes.AddCondition("ShouldTackle", ShouldTackle, "Opponent/chaser: the moment to tackle (close, player has the ball), or a tackle under way.");
			nodes.AddCondition("ShouldSneak", ShouldSneak, "Opponent: the player has not looked at him for a while and he is close enough; or a sneak under way.");
			nodes.AddCondition("HasSeenPassComing", HasSeenPassComing, "Opponent: has seen the player's pass moving (by sight only).");
			nodes.AddCondition("HasSeenOrHeardPassComing", HasSeenOrHeardPassComing, "Opponent: has seen the pass, or is close to its path a reaction time after the kick.");
			nodes.AddCondition("HasMyManJustPassed", HasMyManJustPassed, "Opponent: the team-mate he marks has just passed back to the player.");
			nodes.AddCondition("IsFreeToMove", IsFreeToMove, "Opponent: allowed to move (not on Beginner).");
			nodes.AddCondition("IsSneaking", IsSneaking, "Opponent: in a sneak.");
			nodes.AddCondition("IsTimeToCheckShoulder", IsTimeToCheckShoulder, "Opponent: time for a glance back at his man (on the clock, or unsure where he has gone), or in one.");
			nodes.AddAction("StandAndWatchPlayer", StandAndWatchPlayer, "Opponent: stands and watches the player.");
			nodes.AddAction("Tackle", Tackle, "Opponent/chaser: crouch (the tell), lunge, recover; a fake stands up again.");
			nodes.AddAction("SneakAndSteal", SneakAndSteal, "Opponent: creeps up behind the player and pokes the ball away; freezes when looked at.");
			nodes.AddAction("FindInterceptPoint", FindInterceptPoint, "Opponent: finds a point on the ball's path he reaches in time; fails if none.");
			nodes.AddAction("SprintToBallPath", SprintToBallPath, "Opponent: sprints to the intercept point.");
			nodes.AddAction("CloseDown", CloseDown, "Opponent: closes down the man who just passed back.");
			nodes.AddAction("ReadThePassersEyes", ReadThePassersEyes, "Opponent: notes whether the player looks at his man (moves his marking spot; not his head).");
			nodes.AddAction("HoldThePassingLane", HoldThePassingLane, "Opponent: stands in the lane between the player and his man.");
			nodes.AddCondition("IsToldToHold", IsToldToHold, "Opponent: his man and another marker's man are on a crossing run together; the enemy team rules switched their men, and he holds until his new man comes near.");
			nodes.AddAction("HoldForSwitch", HoldForSwitch, "Opponent: stands where he was when the marks switched, turned to his new man coming his way.");
			nodes.AddCondition("IsToldToCover", IsToldToCover, "Opponent: one of his team is away attacking (sneaking, tackling): the enemy team rules gave him a gap between two team-mates to cover.");
			nodes.AddAction("CoverTheFreeMan", CoverTheFreeMan, "Opponent: stands where the team told him in his gap (its middle, leaned away from the team-mate behind the player).");
			nodes.AddAction("HoldPosition", HoldPosition, "Opponent: stays on his marking spot.");
			nodes.AddAction("SneakingEyes", SneakingEyes, "Opponent (head): watches the player while sneaking; looks away when caught.");
			nodes.AddAction("GlanceAtMyMan", GlanceAtMyMan, "Opponent (head): glances back at his man for a moment.");
			nodes.AddAction("WatchTheBall", WatchTheBall, "Opponent (head): looks at the ball.");
			// The chaser
			nodes.AddAction("RunHimDown", RunHimDown, "Chaser: runs at where the player will be.");
			// Team-mates
			nodes.AddCondition("IsHoldingTheBall", IsHoldingTheBall, "Team-mate: has the ball.");
			nodes.AddCondition("IsOutOfPlay", IsOutOfPlay, "Team-mate: the game is not on.");
			nodes.AddCondition("HasArmsCrossed", HasArmsCrossed, "Team-mate: an F4 who has not woken up yet.");
			nodes.AddCondition("IsThePassForMe", IsThePassForMe, "Team-mate: the pass in play is meant for him.");
			nodes.AddCondition("IsAwakeF4", IsAwakeF4, "Team-mate: an F4 who has woken up.");
			nodes.AddCondition("IsDefenderBehindMe", IsDefenderBehindMe, "Team-mate: an F1 with a defender right behind him.");
			nodes.AddCondition("IsRunner", IsRunner, "Team-mate: an F3 (runs one way).");
			nodes.AddCondition("IsDarter", IsDarter, "Team-mate: an F2 (darts about).");
			nodes.AddCondition("IsToldToCross", IsToldToCross, "Team-mate (plain, F1, F2): the Game Manager paired him with a team-mate close by for a crossing run (AI Manager > Team-mates: crossing runs).");
			nodes.AddAction("CrossRun", CrossRun, "Team-mate: runs towards the other one (past his right) and on, eyes on the ball, until the Game Manager ends the run (Before crossing again).");
			nodes.AddCondition("ShouldCut", ShouldCut, "Team-mate (plain, F2): the man marking him was watching him and has just looked away (after his reaction time); or a cut under way.");
			nodes.AddCondition("CanLookForSpace", CanLookForSpace, "Team-mate: allowed to move (not on Beginner).");
			nodes.AddAction("WaitToPassBack", WaitToPassBack, "Team-mate: waits to pass back.");
			nodes.AddAction("StandStill", StandStill, "Team-mate: stands still.");
			nodes.AddAction("StandArmsCrossed", StandArmsCrossed, "Team-mate: stands with arms crossed.");
			nodes.AddAction("MeetTheBall", MeetTheBall, "Team-mate: runs to meet the pass.");
			nodes.AddAction("RunIntoSpaceHandsUp", RunIntoSpaceHandsUp, "Team-mate: runs, hands up, to the space furthest from the 3 nearest opponents.");
			nodes.AddAction("HoldHimOff", HoldHimOff, "Team-mate: arms out, body between the defender and the ball.");
			nodes.AddAction("RunOneWay", RunOneWay, "Team-mate: keeps running in one direction.");
			nodes.AddAction("PickNextSpot", PickNextSpot, "Team-mate: picks the next open spot (every 1-3 s; with cuts: when he gets there, unless his marker is watching).");
			nodes.AddAction("PickCutSpot", PickCutSpot, "Team-mate: once per cut, the most open spot away from his marker and out of his eyes.");
			nodes.AddAction("CutIntoSpace", CutIntoSpace, "Team-mate: sprints to it (Cuts > speed); done there, or after Cuts > max time.");
			nodes.AddAction("DartIntoSpace", DartIntoSpace, "Team-mate: darts to the spot he picked.");
			nodes.AddAction("LookForSpace", LookForSpace, "Team-mate: scores spots near his place by how open the lane is.");
			nodes.AddAction("MoveIntoSpace", MoveIntoSpace, "Team-mate: moves to the best spot.");
			nodes.AddAction("HoldMyPlace", HoldMyPlace, "Team-mate: stays at his place.");
		}
	}

	void RegisterAi(ai::TreeLibrary& library)
	{
		RegisterNodeFunctions(library.GetNodes());
		// The trees as written in code: used unless a file in assets/ai (made in the editor) replaces them.
		library.AddDefault(BuildOpponentTree(library.GetNodes()));
		library.AddDefault(BuildTeammateTree(library.GetNodes()));
		library.AddDefault(BuildChaserTree(library.GetNodes()));
	}

	namespace
	{
		const ai::BehaviorTree& FindTree(const char* name)
		{
			// The game registers at start-up (ScanPassGame); a test that never did gets it on first use.
			ai::TreeLibrary& library = ai::TreeLibrary::Get();
			if (library.Find(name) == nullptr)
			{
				RegisterAi(library);
			}
			return *library.Find(name);
		}
	}

	const ai::BehaviorTree& GetOpponentTree()
	{
		return FindTree(kOpponentTree);
	}

	const ai::BehaviorTree& GetTeammateTree()
	{
		return FindTree(kTeammateTree);
	}

	const ai::BehaviorTree& GetChaserTree()
	{
		return FindTree(kChaserTree);
	}

	void NoteForDebugger(ai::Agent& agent, const World& world, double now, bool opponent)
	{
		ai::TickContext context(agent, &world, 0.f, now);
		ai::Blackboard& board = agent.Board;
		const int index = GetIndex(context);
		char note[160] = "";
		int state = 0;
		if (opponent)
		{
			const BotFacts* me = GetMe(context);
			board.Erase(keys::DebugMan);
			board.Erase(keys::DebugGuessMan);
			if (me == nullptr)
			{
				agent.DebugNote.clear();
				return;
			}
			board.Set(keys::DebugGuessPlayer, BelievedPlayer(context));
			const int man = me->MarkedFriend;
			if (man >= 0 && man < (int)world.Friends.size())
			{
				board.Set(keys::DebugMan, world.Friends[(size_t)man].Position);
				XMFLOAT2 guess;
				const bool heard = board.Has("HeardAgo");
				const float heardAgo = board.Get<float>("HeardAgo");
				if (BelievedMan(context, guess))
				{
					board.Set(keys::DebugGuessMan, guess);
				}
				// BelievedMan notes HeardAgo as it goes: leave it as the think left it.
				heard ? board.Set("HeardAgo", heardAgo) : board.Erase("HeardAgo");
			}
			// A new man since the last think: a switch (or a swap), shown for 2 s.
			const int before = board.Get<int>("Debug.ManBefore", man);
			if (before != man && before >= 0 && man >= 0)
			{
				board.Set("Debug.SwitchedAt", (float)now);
				board.Set("Debug.SwitchedFrom", before);
			}
			board.Set("Debug.ManBefore", man);
			const bool switched = now - (double)board.Get<float>("Debug.SwitchedAt", -1.0e9f) < 2.0;
			if (me->StandDown)
			{
				std::snprintf(note, sizeof(note), "stood down: a team-mate is attacking");
				state = 3;
			}
			else if (world.AttackingEnemy == index && index >= 0)
			{
				std::snprintf(note, sizeof(note), "the team's attacker");
				state = 3;
			}
			else if (me->CoverFriend >= 0)
			{
				std::snprintf(note, sizeof(note), "covering a gap, leaning to Team-mate %d", me->CoverFriend + 1);
				state = 1;
			}
			else if (me->Hold && man >= 0)
			{
				std::snprintf(note, sizeof(note), "switched on the cross: holds for Team-mate %d (was %d)", man + 1, board.Get<int>("Debug.SwitchedFrom", man) + 1);
				state = 2;
			}
			else if (switched && man >= 0)
			{
				std::snprintf(note, sizeof(note), "switched: now Team-mate %d (was %d)", man + 1, board.Get<int>("Debug.SwitchedFrom") + 1);
				state = 2;
			}
			else if (man >= 0)
			{
				std::snprintf(note, sizeof(note), "marks Team-mate %d", man + 1);
			}
			if (board.Has("HeardAgo"))
			{
				const size_t used = std::strlen(note);
				std::snprintf(note + used, sizeof(note) - used, "%sheard him %.1f s ago", used > 0 ? ", " : "", board.Get<float>("HeardAgo"));
			}
		}
		else
		{
			const BotFacts* me = GetMeFriend(context);
			board.Erase(keys::DebugMarker);
			if (me == nullptr)
			{
				agent.DebugNote.clear();
				return;
			}
			const BotFacts* marker = FindMyMarker(world, index, me->Position);
			if (marker != nullptr)
			{
				board.Set(keys::DebugMarker, marker->Position);
				board.Set(keys::DebugMarkerWatching, IsLookingAt(world, *marker, me->Position));
			}
			if (me->CrossWith >= 0)
			{
				std::snprintf(note, sizeof(note), "crossing with Team-mate %d", me->CrossWith + 1);
				state = 4;
			}
			else if (board.Get<bool>("Cutting"))
			{
				std::snprintf(note, sizeof(note), "cutting: his marker looked away");
				state = 5;
			}
		}
		board.Set(keys::DebugTeamState, state);
		agent.DebugNote = note;
	}

	void ResetAgent(ai::Agent& agent, const ai::BehaviorTree& tree, int index, uint32_t seed, double now)
	{
		agent.SetTree(&tree);
		agent.Random.seed(seed);
		agent.Board.Set(keys::Index, index);
		// First shoulder check soon, at a different moment for each.
		std::uniform_real_distribution<float> first(0.3f, 1.5f);
		agent.Board.Set("NextCheck", (float)now + first(agent.Random));
		// A new layout is a new picture to scan: "not looked at for a while" counts from here.
		agent.Board.Set(keys::LookedAtMeAt, (float)now);
	}
}
