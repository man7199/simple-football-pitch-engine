#include "game/GameManager.h"

#include "ai/TreeLibrary.h"
#include "game/AiManager.h"
#include "game/SoundEvents.h"
#include "core/JobSystem.h"
#include "core/Input.h"
#include "core/Json.h"
#include "core/Log.h"
#include "game/BallComponent.h"
#include "game/BotComponent.h"
#include "game/DeadZoneComponent.h"
#include "game/Figure.h"
#include "game/Formation.h"
#include "game/LeagueData.h"
#include "game/PlayerComponent.h"
#include "game/Prefabs.h"
#include "render/MeshRenderer.h"
#include "scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace DirectX;

namespace ge
{
	namespace
	{
		// The stands' front barrier stands this far out from their front line (prefab: kWallThickness).
		constexpr float kBarrierThickness = 30.f;
	}

	namespace
	{
		XMFLOAT2 Direction(float yawDegrees)
		{
			const float radians = XMConvertToRadians(yawDegrees);
			return { std::cos(radians), std::sin(radians) };
		}

		float WrapDegrees(float angle)
		{
			angle = std::fmod(angle + 180.f, 360.f);
			return angle < 0.f ? angle + 180.f : angle - 180.f;
		}

		float Distance2D(const XMFLOAT2& a, const XMFLOAT2& b)
		{
			return std::hypot(a.x - b.x, a.y - b.y);
		}

		XMFLOAT2 Flat(const XMFLOAT3& v)
		{
			return { v.x, v.y };
		}

		/** From a point to the nearest point of the line from one place to another. */
		float GetDistanceToLine(const XMFLOAT2& point, const XMFLOAT2& from, const XMFLOAT2& to)
		{
			const XMFLOAT2 line = { to.x - from.x, to.y - from.y };
			const float length2 = std::max(line.x * line.x + line.y * line.y, 0.0001f);
			const float along = std::clamp(((point.x - from.x) * line.x + (point.y - from.y) * line.y) / length2, 0.f, 1.f);
			return Distance2D(point, { from.x + line.x * along, from.y + line.y * along });
		}

		const char* const kLevelNames[] = { "Beginner", "Amateur", "Semi-Pro", "Professional", "Championship" };

		constexpr float kResultMessageDuration = 2.2f;
		const XMFLOAT3 kGoodColor = { 0.3f, 1.f, 0.4f };
		const XMFLOAT3 kBadColor = { 1.f, 0.35f, 0.25f };

		constexpr int kRestartKey = 'R';
	}

	// ---------------------------------------------------------------------------------------------
	// Settings
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::OnValidate()
	{
		BallsPerLevel = std::max(BallsPerLevel, 1);
		NumLevels = std::clamp(NumLevels, 1, 5);
		NumLives = std::clamp(NumLives, 1, 9);
		StartLevel = std::clamp(StartLevel, 1, NumLevels);
		RecentreBeyond = std::max(RecentreBeyond, 0.f);
		PlayerPlace = std::clamp(PlayerPlace, 0, football::kFormationPlaces - 1);
		FormationJitter = std::max(FormationJitter, 0.f);
		FormationMaxDistance = std::max(FormationMaxDistance, 1000.f);
		EndlessStartLevel = std::clamp(EndlessStartLevel, 1, NumLevels);
		FreePlayLevel = std::clamp(FreePlayLevel, 1, NumLevels);
		FreePlayLives = std::max(FreePlayLives, 1);
		FreePlayTime = std::max(FreePlayTime, 0.5f);
		NumTeammates = std::clamp(NumTeammates, 1, 11);
		PlayerModelHeight = std::clamp(PlayerModelHeight, 0.f, 400.f);
		PlayerModelTurn = WrapDegrees(PlayerModelTurn);
		NumOpponents = std::clamp(NumOpponents, 0, 11);
		DashSpeed = std::clamp(DashSpeed, 0.f, 6000.f);
		DashTime = std::clamp(DashTime, 0.f, 60.f);
		DashInvulnerableTime = std::clamp(DashInvulnerableTime, 0.f, 60.f);
		EndlessNumTeammates = std::clamp(EndlessNumTeammates, 1, 11);
		EndlessNumOpponents = std::clamp(EndlessNumOpponents, 0, 11);
		MaxPassDistance = std::max(MaxPassDistance, MinPassDistance);
		SpreadHalfAngle = std::clamp(SpreadHalfAngle, 10.f, 180.f);
		ZoneFrontAngle = std::clamp(ZoneFrontAngle, 0.f, 180.f);
		ZoneMiddleAngle = std::clamp(ZoneMiddleAngle, 0.f, 180.f);
		ZoneBackAngle = std::clamp(ZoneBackAngle, 0.f, 180.f);
		ZoneHalfWidth = std::clamp(ZoneHalfWidth, 0.f, 60.f);
		MinBotSpacing = std::max(MinBotSpacing, 0.f);
		EndlessSpreadHalfAngle = std::clamp(EndlessSpreadHalfAngle, 10.f, 120.f);
		EndlessMinZoneGap = std::max(EndlessMinZoneGap, 100.f);
		MaxSpeedScale = std::max(MaxSpeedScale, 1.f);
		CloseDownSpeedScale = std::max(CloseDownSpeedScale, 1.f);
		Upgrades.Validate();
	}

	AiManagerComponent* GameManagerComponent::FindAiManager() const
	{
		const Scene* scene = GetSceneOfOwner();
		return scene != nullptr ? scene->FindComponent<AiManagerComponent>() : nullptr;
	}

	const AiManagerComponent& GameManagerComponent::GetAi() const
	{
		const AiManagerComponent* ai = FindAiManager();
		return ai != nullptr ? *ai : AiManagerComponent::GetDefaults();
	}

	const football::AiProfile& GameManagerComponent::GetAiProfile() const
	{
		return GetAi().GetProfile(GetLevel());
	}

	std::string GameManagerComponent::GetSetupProblem() const
	{
		const Scene* scene = GetSceneOfOwner();
		if (scene == nullptr)
		{
			return "The Game Manager is not in a scene.";
		}

		const GameObject* ball = scene->Find(Ball);
		if (ball == nullptr)
		{
			return "Game Manager: set the Ball slot.";
		}
		if (ball->GetComponent<BallComponent>() == nullptr)
		{
			return "Game Manager: the Ball slot holds '" + ball->GetName() + "', which has no Ball component.";
		}

		const struct { GameObject::Id Id; const char* Slot; } templates[] = {
			{ FriendlyBotTemplate, "Friendly bot template" },
			{ EnemyBotTemplate, "Enemy bot template" },
		};
		for (const auto& slot : templates)
		{
			const GameObject* object = scene->Find(slot.Id);
			if (object == nullptr)
			{
				return std::string("Game Manager: set the ") + slot.Slot + " slot.";
			}
			if (object->GetComponent<BotComponent>() == nullptr)
			{
				return std::string("Game Manager: the ") + slot.Slot + " holds '" + object->GetName() + "', which has no Bot component.";
			}
		}
		return {};
	}

	// ---------------------------------------------------------------------------------------------
	// Difficulty (AFootballDrillManager)
	// ---------------------------------------------------------------------------------------------

	int GameManagerComponent::GetLevel() const
	{
		return std::min(GetTier(), std::max(NumLevels, 1) - 1);
	}

	const char* GameManagerComponent::GetLevelName(int level)
	{
		return kLevelNames[std::clamp(level, 0, 4)];
	}

	float GameManagerComponent::GetSpeedScale() const
	{
		// Level 2 is the base speed and every set of passes after it adds a bit, through the endless level.
		const int tiersAboveFirst = std::max(GetTier() - 1, 0);
		return std::min(1.f + SpeedGainPerLevel * (float)tiersAboveFirst, MaxSpeedScale);
	}

	float GameManagerComponent::GetReturnPassScale() const
	{
		return std::max(ReturnPassSpeedByLevel[std::clamp(GetLevel(), 0, 4)], 0.1f);
	}

	float GameManagerComponent::GetDecisionTime() const
	{
		if (m_FreePlay)
		{
			return FreePlayTime;
		}
		const float passes = (float)m_PassesPlayed;
		const float startPass = (float)ClockShrinkStartPass;
		const float midPass = std::max((float)ClockMidPass, startPass + 1.f);
		const float minPass = std::max((float)ClockMinPass, midPass + 1.f);
		float time = DecisionTimeMin;
		if (passes <= startPass)
		{
			time = DecisionTimeStart;
		}
		else if (passes <= midPass)
		{
			time = DecisionTimeStart + (DecisionTimeMid - DecisionTimeStart) * (passes - startPass) / (midPass - startPass);
		}
		else if (passes <= minPass)
		{
			time = DecisionTimeMid + (DecisionTimeMin - DecisionTimeMid) * (passes - midPass) / (minPass - midPass);
		}
		return time * m_Upgrades.GetFactor(football::Upgrade::MoreTime, Upgrades);
	}

	// ---------------------------------------------------------------------------------------------
	// Helpers
	// ---------------------------------------------------------------------------------------------

	Scene* GameManagerComponent::GetSceneOfOwner() const
	{
		return GetOwner() != nullptr ? GetOwner()->GetScene() : nullptr;
	}

	PlayerComponent* GameManagerComponent::GetPlayer() const
	{
		const Scene* scene = GetSceneOfOwner();
		GameObject* object = scene != nullptr ? scene->Find(m_Player) : nullptr;
		return object != nullptr ? object->GetComponent<PlayerComponent>() : nullptr;
	}

	BallComponent* GameManagerComponent::GetBall() const
	{
		const Scene* scene = GetSceneOfOwner();
		GameObject* object = scene != nullptr ? scene->Find(Ball) : nullptr;
		return object != nullptr ? object->GetComponent<BallComponent>() : nullptr;
	}

	BotComponent* GameManagerComponent::GetBot(const BotSlot& slot) const
	{
		const Scene* scene = GetSceneOfOwner();
		GameObject* object = scene != nullptr ? scene->Find(slot.Id) : nullptr;
		return object != nullptr ? object->GetComponent<BotComponent>() : nullptr;
	}

	XMFLOAT2 GameManagerComponent::GetGroundOf(const BotSlot& slot) const
	{
		const Scene* scene = GetSceneOfOwner();
		const GameObject* object = scene != nullptr ? scene->Find(slot.Id) : nullptr;
		return object != nullptr ? Flat(object->GetTransform().Position) : slot.Home;
	}

	XMFLOAT2 GameManagerComponent::GetPlayerGround() const
	{
		const PlayerComponent* player = GetPlayer();
		return player != nullptr ? player->GetGroundPosition() : XMFLOAT2{ 0.f, 0.f };
	}

	XMFLOAT3 GameManagerComponent::GetBallLocation() const
	{
		const BallComponent* ball = GetBall();
		return ball != nullptr ? ball->GetCenter() : XMFLOAT3{ 0.f, 0.f, 0.f };
	}

	XMFLOAT3 GameManagerComponent::GetBallVelocity() const
	{
		const BallComponent* ball = GetBall();
		return ball != nullptr ? ball->Velocity : XMFLOAT3{ 0.f, 0.f, 0.f };
	}

	void GameManagerComponent::StopBall()
	{
		if (BallComponent* ball = GetBall())
		{
			ball->Stop();
		}
	}

	float GameManagerComponent::RandomRange(float low, float high)
	{
		return std::uniform_real_distribution<float>(low, high)(m_Random);
	}

	int GameManagerComponent::RandomInt(int low, int high)
	{
		return high <= low ? low : std::uniform_int_distribution<int>(low, high)(m_Random);
	}

	void GameManagerComponent::SetState(State state)
	{
		if (state == State::GameOver && m_State != State::GameOver)
		{
			SoundEvents::Post(SoundEvent::Whistle, GetBallLocation(), 1.f);	// the final whistle
		}
		m_State = state;
		m_StateTime = 0.f;
		m_HolderKickStarted = false;
	}

	void GameManagerComponent::ShowResult(DrillMessage message, const XMFLOAT3& color, int livesLeftToShow)
	{
		if (m_RoundOpen && message != DrillMessage::None && message != DrillMessage::Go)
		{
			CloseRound(message);
		}
		m_Hud.ResultMessage = message;
		m_Hud.ResultLivesLeft = livesLeftToShow;
		m_Hud.ResultColor = color;
		m_Hud.ResultMessageTimeLeft = kResultMessageDuration;
	}

	XMFLOAT2 GameManagerComponent::GetPointOnBallPath(const XMFLOAT2& location) const
	{
		const XMFLOAT3 ball = GetBallLocation();
		const XMFLOAT3 velocity = GetBallVelocity();
		const float speed = std::hypot(velocity.x, velocity.y);
		if (speed < 50.f)
		{
			return Flat(ball);
		}

		// Rough distance the ball still has in it, so nobody runs to a point it will never reach.
		const float remaining = std::clamp(speed * speed / 300.f + 200.f, 200.f, 4500.f);
		const XMFLOAT2 direction = { velocity.x / speed, velocity.y / speed };
		const float along = std::clamp((location.x - ball.x) * direction.x + (location.y - ball.y) * direction.y, 0.f, remaining);
		return { ball.x + direction.x * along, ball.y + direction.y * along };
	}

	// ---------------------------------------------------------------------------------------------
	// Play: spawning (AFootballDrillManager::Initialize)
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::SpawnBots(Scene& scene, GameObject::Id templateId, int count, const char* namePrefix, std::vector<BotSlot>& outSlots)
	{
		for (int i = 0; i < count; ++i)
		{
			GameObject* bot = scene.Duplicate(templateId);
			if (bot == nullptr || bot->GetComponent<BotComponent>() == nullptr)
			{
				return;
			}
			bot->SetName(std::string(namePrefix) + " " + std::to_string(i + 1));
			bot->SetActive(true);	// the template has been hidden already
			bot->GetComponent<BotComponent>()->ShirtNumber = i + 2;
			bot->ValidateComponents();

			BotSlot slot;
			slot.Id = bot->GetId();
			outSlots.push_back(slot);
		}
	}

	void GameManagerComponent::ApplyPlayerSettings(PlayerComponent& player) const
	{
		using football::Upgrade;
		PlayerComponent::RunBoosts& boosts = player.Boosts;
		boosts.Run = m_Upgrades.GetFactor(Upgrade::RunSpeed, Upgrades);
		boosts.Kick = m_Upgrades.GetFactor(Upgrade::PassPower, Upgrades);
		boosts.Charge = m_Upgrades.GetFactor(Upgrade::KickCharge, Upgrades);
		boosts.ScanSpeed = m_Upgrades.GetFactor(Upgrade::ScanSpeed, Upgrades);
		boosts.ScanAngle = m_Upgrades.GetAmount(Upgrade::ScanAngle, Upgrades);
		boosts.View = m_Upgrades.GetAmount(Upgrade::WiderView, Upgrades);
		boosts.ScanView = m_Upgrades.GetAmount(Upgrade::ScanView, Upgrades);

		const float dash = DashSpeed * m_Upgrades.GetFactor(Upgrade::DashSpeed, Upgrades);
		player.DashSpeedScale = std::max(dash / std::max(player.MaxWalkSpeed, 1.f), boosts.Run);	// never slower than running
		player.DashTime = DashTime > 0.f ? DashTime + m_Upgrades.GetAmount(Upgrade::DashTime, Upgrades) : 0.f;
		player.DashInvulnerableTime = DashInvulnerableTime;
	}

	// ---------------------------------------------------------------------------------------------
	// Upgrades (Upgrades.h)
	// ---------------------------------------------------------------------------------------------

	bool GameManagerComponent::HasUpgrades() const
	{
		if (!Upgrades.Enabled)
		{
			return false;
		}
		return m_Endless ? Upgrades.InEndless : (m_FreePlay ? Upgrades.InFreePlay : Upgrades.InStartGame) && GetLevel() + 1 >= Upgrades.FromLevel;
	}

	void GameManagerComponent::OfferUpgrades()
	{
		m_UpgradeDue = false;
		if (m_State == State::NotStarted || m_State == State::InMenu || m_State == State::GameOver)
		{
			return;
		}
		std::array<bool, football::kUpgradeCount> usable;
		usable.fill(true);
		usable[(size_t)football::Upgrade::DashSpeed] = DashTime > 0.f;	// (else he cannot dash)
		usable[(size_t)football::Upgrade::DashTime] = DashTime > 0.f;
		usable[(size_t)football::Upgrade::MoreTime] = !m_FreePlay;		// FREE PLAY has a time of its own
		m_Upgrades.Deal(Upgrades, usable, m_UpgradeRandom);
	}

	void GameManagerComponent::AimCurvedPass(PlayerComponent& player, float deltaSeconds) const
	{
		// Worked out all the time he aims, not only at the kick: the dots he sees bend as the pass will. It
		// follows a little behind his aim, so they do not jump about.
		const float most = XMConvertToRadians(m_Upgrades.GetAmount(football::Upgrade::PassCurve, Upgrades));
		const bool playing = m_State == State::PlayerHasBall || m_State == State::Returning;
		const BallComponent* ball = most > 0.f && playing ? player.FindBallInRange() : nullptr;
		if (ball == nullptr)
		{
			player.PassBend = BallComponent::Bend();
			return;
		}
		const BallComponent::Bend wanted = FindPassBend(player, *ball, most);
		const float follow = player.PassBend.Length > 0.f ? std::clamp(deltaSeconds * 12.f, 0.f, 1.f) : 1.f;
		player.PassBend.Angle += (wanted.Angle - player.PassBend.Angle) * follow;
		player.PassBend.Length = wanted.Length;
	}

	BallComponent::Bend GameManagerComponent::FindPassBend(const PlayerComponent& player, const BallComponent& ball, float most) const
	{
		// Everything seen from the ball, along the straight pass (x) and to the right of it (y).
		const XMFLOAT3 kick = player.GetKickDirection();
		const float flat = std::max(std::hypot(kick.x, kick.y), 0.01f);
		const XMFLOAT2 way = { kick.x / flat, kick.y / flat };
		const float speed = player.GetKickSpeed(player.GetPowerScale()) * flat;
		const XMFLOAT2 from = Flat(ball.GetCenter());
		const auto seen = [&](const XMFLOAT2& at)
		{
			const XMFLOAT2 to = { at.x - from.x, at.y - from.y };
			return XMFLOAT2{ to.x * way.x + to.y * way.y, to.y * way.x - to.x * way.y };
		};

		// The team-mate it is meant for: the nearest to the way he aims, within a few degrees.
		BallComponent::Bend none;
		none.Length = 1000.f;
		float nearest = std::tan(XMConvertToRadians(10.f) + most);
		XMFLOAT2 mate = { 0.f, 0.f };
		for (const BotSlot& slot : m_Friends)
		{
			const BotComponent* bot = slot.Active ? GetBot(slot) : nullptr;
			if (bot == nullptr)
			{
				continue;
			}
			// Where he is when the ball gets there: a pass into his run stays one.
			const XMFLOAT2 at = GetGroundOf(slot);
			const XMFLOAT2 run = bot->GetVelocity();
			const float ballTime = std::min(ball.GetRollTime(speed, ball.GetSpeedAfter(speed, Distance2D(from, at))), 1.5f);
			const XMFLOAT2 there = seen({ at.x + run.x * ballTime, at.y + run.y * ballTime });
			if (there.x > 200.f && std::fabs(there.y) < nearest * there.x)
			{
				nearest = std::fabs(there.y) / there.x;
				mate = there;
			}
		}
		const float reach = ball.GetRollDistance(speed, 0.f);
		const float distance = std::min(mate.x, reach);
		if (distance < 200.f)
		{
			return none;	// nobody there: straight
		}

		// The opponents between them: when the ball comes by, how far can each have come?
		struct Opponent
		{
			XMFLOAT2 At;
			float Reach;
		};
		std::vector<Opponent> opponents;
		for (size_t i = 0; i < m_Enemies.size(); ++i)
		{
			const BotSlot& slot = m_Enemies[i];
			if (!slot.Active || GetBot(slot) == nullptr)
			{
				continue;
			}
			const XMFLOAT2 at = seen(GetGroundOf(slot));
			if (at.x < 50.f || at.x > distance + 100.f)
			{
				continue;
			}
			const float ballTime = ball.GetRollTime(speed, ball.GetSpeedAfter(speed, std::min(at.x, distance)));
			const float sprint = GetTopSpeed(slot) > 0.f ? GetTopSpeed(slot) : EnemySpeed * GetSpeedScale() * 1.25f;
			const float late = GetReactionTime(slot, true, GetTypeNow(i));
			opponents.push_back({ at, EnemyReach + sprint * m_AiWorld.EnemyPace * std::max(ballTime - late, 0.f) });
		}

		// The bend with the most room past all of them that still gets to him. It turns over the first two
		// thirds of the way and goes on straight.
		BallComponent::Bend best = none;
		best.Length = distance * 0.66f;
		float bestScore = -1.0e30f;
		constexpr int kTries = 6;	// to each side
		for (int i = -kTries; i <= kTries; ++i)
		{
			const float angle = most * (float)i / (float)kTries;
			const auto side = [&](float along)
			{
				return along < best.Length ? 0.5f * angle * along * along / best.Length : angle * (along - 0.5f * best.Length);
			};
			float room = 200.f;
			for (const Opponent& opponent : opponents)
			{
				room = std::min(room, std::fabs(opponent.At.y - side(std::min(opponent.At.x, distance))) - opponent.Reach);
			}
			const float past = std::max(std::fabs(mate.y - side(distance)) - 40.f, 0.f);	// how far it goes past him
			const bool sameWay = angle * player.PassBend.Angle > 0.f;
			const float score = room - past - 5.f * std::fabs((float)i / (float)kTries) + (sameWay ? 15.f : 0.f);
			if (score > bestScore)
			{
				bestScore = score;
				best.Angle = angle;
			}
		}
		return best;
	}

	void GameManagerComponent::SpawnPlayer(Scene& scene)
	{
		// The player stands where the ball was put in the editor, facing along the pitch (+X), looking
		// a little down at the ball.
		const XMFLOAT3 ball = GetBallLocation();
		GameObject& object = scene.CreateObject("Player");
		PlayerComponent& player = object.AddComponent<PlayerComponent>();
		player.Ball = Ball;
		player.ScanAngle = ScanAngle;
		player.ScanSpeed = ScanSpeed;
		player.EyeHeight = EyeHeight;
		ApplyPlayerSettings(player);
		player.PlaceAt({ ball.x - HoldDistance, ball.y });
		player.SetView(0.f, XMConvertToRadians(-12.f));
		player.BodyBack = PlayerBodyBack;
		player.OnBeginPlay();	// spawned during BeginPlay, so it does not get the call from the scene

		// His body, only to be seen: the team-mates' figure (their template's parts, or the player model
		// they wear), in his own kit. Not saved: the player exists only while playing.
		const GameObject* mate = PlayerBody ? scene.Find(FriendlyBotTemplate) : nullptr;
		const MeshRenderer* mateBody = mate != nullptr ? mate->GetComponent<MeshRenderer>() : nullptr;
		if (mateBody != nullptr && figure::Has(*mateBody))
		{
			MeshRenderer& body = object.AddComponent<MeshRenderer>();
			body.Parts = mateBody->Parts;
			body.Shadow = mateBody->Shadow;
			body.Visible = true;
			for (MeshPart& part : body.Parts)
			{
				if (part.Name == prefab::kShirtPart || part.Name == prefab::kShortsPart || part.Name == "SleeveL" || part.Name == "SleeveR"
					|| part.Name == "SockL" || part.Name == "SockR")
				{
					part.Color = PlayerKitColor;
				}
				else if (part.Name == "BootL" || part.Name == "BootR")
				{
					part.Color = { PlayerKitColor.x * 0.6f, PlayerKitColor.y * 0.6f, PlayerKitColor.z * 0.6f };
				}
				part.Hidden = false;
			}
		}

		// Kicks are reported straight away. The manager is looked up by id each time rather than
		// captured as a pointer, so a stale player can never call into a deleted manager.
		Scene* scenePointer = &scene;
		const GameObject::Id managerId = GetOwner()->GetId();
		player.OnKicked = [scenePointer, managerId](float powerScale)
		{
			if (GameObject* managerObject = scenePointer->Find(managerId))
			{
				if (GameManagerComponent* manager = managerObject->GetComponent<GameManagerComponent>())
				{
					manager->HandlePlayerKick(powerScale);
				}
			}
		};
		player.OnFaked = [scenePointer, managerId](const XMFLOAT3& velocity)
		{
			if (GameObject* managerObject = scenePointer->Find(managerId))
			{
				if (GameManagerComponent* manager = managerObject->GetComponent<GameManagerComponent>())
				{
					manager->HandlePlayerFake(velocity);
				}
			}
		};
		m_Player = object.GetId();
	}

	void GameManagerComponent::OnBeginPlay()
	{
		m_Friends.clear();
		m_Enemies.clear();
		m_Detours.clear();
		m_Player = GameObject::kInvalidId;
		m_Random.seed(RandomSeed != 0 ? RandomSeed : (unsigned)std::chrono::steady_clock::now().time_since_epoch().count());
		m_TeamPlayRandom.seed(RandomSeed != 0 ? RandomSeed * 2654435761u + 1u : (unsigned)std::chrono::steady_clock::now().time_since_epoch().count() + 1u);
		m_UpgradeRandom.seed(RandomSeed != 0 ? RandomSeed * 40503u + 7u : (unsigned)std::chrono::steady_clock::now().time_since_epoch().count() + 7u);
		m_Upgrades.Reset();
		m_UpgradeDue = false;
		m_ListenTells = 0;
		m_CrossRuns = 0;
		m_CrossNextCheck = 0.0;
		m_Presser = -1;
		m_PressMen.clear();
		m_PressLeft = -1;
		m_Fake = football::FakePass();
		m_RunFriends = 0;
		m_Time = 0.f;
		m_Hud = DrillHudState();
		SetState(State::NotStarted);

		Scene* scene = GetSceneOfOwner();
		const std::string problem = GetSetupProblem();
		if (scene == nullptr || !problem.empty())
		{
			GE_LOG("%s", problem.c_str());
			return;
		}

		if (HideSceneBots)
		{
			for (const std::unique_ptr<GameObject>& object : scene->GetObjects())
			{
				if (object->GetComponent<BotComponent>() != nullptr)
				{
					object->SetActive(false);
				}
			}
		}

		// Both teams once, as many as the larger mode needs (a run puts the rest away); they are moved
		// around from then on. One spare opponent for the later levels.
		SpawnBots(*scene, FriendlyBotTemplate, std::max(NumTeammates, EndlessNumTeammates), "Team-mate", m_Friends);
		SpawnBots(*scene, EnemyBotTemplate, std::max(std::min(NumOpponents + 1, NumTeammates), std::min(EndlessNumOpponents + 1, EndlessNumTeammates)), "Opponent", m_Enemies);
		// The ENDLESS chaser: one more opponent, kept hidden until a run sends it.
		{
			std::vector<BotSlot> chaser;
			SpawnBots(*scene, EnemyBotTemplate, 1, "Chaser", chaser);
			m_Chaser = chaser.empty() ? BotSlot() : chaser.front();
			m_Chaser.Type = (uint8_t)football::EnemyType::Chaser;
			m_Chaser.MarkedFriend = -1;
			if (BotComponent* bot = GetBot(m_Chaser))
			{
				bot->ShirtNumber = 99;
			}
			SetBotActive(m_Chaser, false);
		}
		m_Senses.Clear();
		ResetAgents();
		SpawnPlayer(*scene);
		m_Endless = false;
		m_FreePlay = false;
		if (DeadZoneComponent* zone = GetDeadZone())
		{
			zone->GetOwner()->SetActive(false);	// only on the pitch during an ENDLESS run
		}
		if (m_Friends.empty())
		{
			return;
		}

		m_LivesLeft = GetStartLives();
		if (StartInMenu)
		{
			// Everything is ready; the main menu decides when it starts.
			PutBotsAway();
			PutBallAtPlayersFeet();
			SetState(State::InMenu);
		}
		else
		{
			// Straight into the drill. Ready first: RestartDrill does nothing before play has started.
			SetState(State::InMenu);
			RestartDrill();
		}
		GE_LOG("ScanPass: %zu team-mates, %zu opponents", m_Friends.size(), m_Enemies.size());
	}

	void GameManagerComponent::OnEndPlay()
	{
		// The copies were made in play mode; the editor puts the scene back as it was.
		m_Director.Reset(FindAiManager(), *this);
		m_RoundOpen = false;
		m_StandRows.clear();
		m_StandsBuilt = false;
		m_EndlessStandsShown = false;
		m_HasCorridor = false;
		m_Friends.clear();
		m_Enemies.clear();
		m_Chaser = BotSlot();
		m_Player = GameObject::kInvalidId;
		SetState(State::NotStarted);
	}

	void GameManagerComponent::SetBotActive(BotSlot& slot, bool active)
	{
		slot.Active = active;
		const Scene* scene = GetSceneOfOwner();
		if (GameObject* object = scene != nullptr ? scene->Find(slot.Id) : nullptr)
		{
			object->SetActive(active);
			if (!active)
			{
				if (BotComponent* bot = object->GetComponent<BotComponent>())
				{
					bot->StopMoving();
				}
			}
		}
	}

	void GameManagerComponent::PutBotsAway()
	{
		m_Presser = -1;
		for (BotSlot& slot : m_Friends)
		{
			SetBotActive(slot, false);
		}
		for (BotSlot& slot : m_Enemies)
		{
			SetBotActive(slot, false);
		}
		if (m_Chaser.Active)
		{
			SetBotActive(m_Chaser, false);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Menus: start, free play, back to the menu
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::RestartDrill()
	{
		if (!IsReady())
		{
			return;
		}
		// A new run (ENDLESS or not): the director's changes undone, its record cleared; no upgrades yet.
		m_Director.Reset(FindAiManager(), *this);
		m_RoundOpen = false;
		m_Upgrades.Reset();
		m_UpgradeDue = false;
		// StartLevel is an engine addition for testing the later levels; 1 is the real start.
		m_PassesPlayed = (std::clamp(StartLevel, 1, NumLevels) - 1) * BallsPerLevel;
		if (m_Endless) {
			m_PassesPlayed = (std::clamp(EndlessStartLevel, 1, NumLevels) - 1) * BallsPerLevel;
		}
		else if (m_FreePlay)
		{
			m_PassesPlayed = (std::clamp(FreePlayLevel, 1, NumLevels) - 1) * BallsPerLevel;
		}
		m_PassesCompleted = 0;
		m_LivesLeft = GetStartLives();
		m_HolderFriend = -1;
		m_HolderEnemy = -1;
		m_Hud = DrillHudState();
		++m_RunNumber;

		// Both START GAME and ENDLESS start on the centre spot (the middle of the pitch), facing along
		// it, wherever the last run left him. The ball goes to his feet below.
		if (PlayerComponent* player = GetPlayer(); player != nullptr && StartOnCentreSpot)
		{
			// In the formation: on his own place. A forward starts facing his own team (they are all
			// behind him), everybody else facing the way it attacks.
			const XMFLOAT2 spot = GetPlayerSpot();
			const bool back = UsesFormation() && football::GetFormationPlace(PlayerPlace).InLine == football::Line::Attack;
			player->PlaceAt({ spot.x + (back ? HoldDistance : -HoldDistance), spot.y });
			player->SetView(back ? XM_PI : 0.f, XMConvertToRadians(-12.f));
		}

		// No chaser yet: the first of a run comes after the respawn delay (ENDLESS only).
		if (m_Chaser.Active)
		{
			SetBotActive(m_Chaser, false);
		}
		m_ChaserTackled = false;
		{
			const football::ChaserSettings& chaser = GetAi().Chaser;
			m_ChaserNextSpawn = m_Time + RandomRange(chaser.RespawnDelayMin, chaser.RespawnDelayMax);
		}

		// ENDLESS: the run goes the way the player faces now, with the zone behind him. Otherwise the
		// zone is put away and the player stays on the pitch.
		if (m_Endless)
		{
			BeginEndlessRun();
		}
		else
		{
			if (DeadZoneComponent* zone = GetDeadZone())
			{
				zone->StopRun();
				zone->GetOwner()->SetActive(false);
			}
			if (PlayerComponent* player = GetPlayer())
			{
				player->ClampToArea = true;
				player->ClampToCorridor = false;
			}
			ShowEndlessStands(false);
		}

		// Everybody this mode plays with back on the pitch, the others put away (LayoutBots then decides
		// which opponents this level uses).
		m_RunFriends = std::clamp(m_Endless ? EndlessNumTeammates : NumTeammates, 1, (int)m_Friends.size());
		for (int i = 0; i < (int)m_Friends.size(); ++i)
		{
			SetBotActive(m_Friends[(size_t)i], i < m_RunFriends);
		}
		for (BotSlot& slot : m_Enemies)
		{
			SetBotActive(slot, true);
		}

		RollBotTypes();
		RollPlayers();
		LayoutBots(-1, -1);
		GiveBallToPlayer(true);
		ShowResult(DrillMessage::Go, kGoodColor);
		SoundEvents::Post(SoundEvent::Whistle, GetBallLocation(), 0.f);
	}

	void GameManagerComponent::StartFreePlay()
	{
		m_Endless = false;
		m_FreePlay = true;
		RestartDrill();
	}

	void GameManagerComponent::ReturnToMenu()
	{
		if (!IsReady())
		{
			return;
		}
		m_Director.Reset(FindAiManager(), *this);
		m_RoundOpen = false;
		m_Upgrades.Reset();
		m_UpgradeDue = false;
		StopBall();
		PutBotsAway();
		m_HolderFriend = -1;
		m_HolderEnemy = -1;
		if (DeadZoneComponent* zone = GetDeadZone())
		{
			zone->StopRun();
			zone->GetOwner()->SetActive(false);
		}
		ShowEndlessStands(false);
		if (PlayerComponent* player = GetPlayer())
		{
			player->ClampToCorridor = false;
		}
		m_Hud.Active = false;
		m_Hud.EndlessRun = false;
		m_Hud.FreePlay = false;
		m_Hud.GameOver = false;
		m_Hud.ResultMessageTimeLeft = 0.f;
		SetState(State::InMenu);
	}

	// ---------------------------------------------------------------------------------------------
	// The ball and the player
	// ---------------------------------------------------------------------------------------------

	XMFLOAT3 GameManagerComponent::GetHoldLocation() const
	{
		// Just clear of the player's capsule, in front of where he faces (not where he glances).
		const PlayerComponent* player = GetPlayer();
		const BallComponent* ball = GetBall();
		const XMFLOAT2 ground = GetPlayerGround();
		const float yaw = player != nullptr ? player->GetYaw() : 0.f;
		const float radius = ball != nullptr ? ball->GetWorldRadius() : 11.f;
		return { ground.x + std::cos(yaw) * HoldDistance, ground.y + std::sin(yaw) * HoldDistance, radius + 0.5f };
	}

	void GameManagerComponent::PutBallAtPlayersFeet()
	{
		if (BallComponent* ball = GetBall())
		{
			ball->Stop();
			ball->TeleportTo(GetHoldLocation());
		}
	}

	void GameManagerComponent::HoldBall(float deltaSeconds)
	{
		// The ball glides the last bit to the player's feet and then stays with him. It is the same ball
		// that was passed to him: it is moved from where it is, never put somewhere new.
		BallComponent* ball = GetBall();
		const PlayerComponent* player = GetPlayer();
		if (ball == nullptr || player == nullptr)
		{
			return;
		}
		XMFLOAT3& center = ball->GetOwner()->GetTransform().Position;

		// Carry it along with the player's own movement first, then close the remaining gap (VInterpTo
		// at speed 16). Without that it would trail behind a running player.
		const XMFLOAT3 velocity = player->GetVelocity();
		const XMFLOAT3 carried = { center.x + velocity.x * deltaSeconds, center.y + velocity.y * deltaSeconds, center.z + velocity.z * deltaSeconds };
		const XMFLOAT3 hold = GetHoldLocation();
		const float t = std::clamp(deltaSeconds * 16.f, 0.f, 1.f);
		center = { carried.x + (hold.x - carried.x) * t, carried.y + (hold.y - carried.y) * t, carried.z + (hold.z - carried.z) * t };
		ball->Stop();
	}

	void GameManagerComponent::GiveBallToPlayer(bool bringBall)
	{
		if (bringBall)
		{
			PutBallAtPlayersFeet();
		}
		else
		{
			StopBall();
		}
		m_HolderFriend = -1;
		m_HolderEnemy = -1;
		m_Fake.OnThisBall = 0;
		m_DecisionTimeTotal = GetDecisionTime();
		m_DecisionTimeLeft = m_DecisionTimeTotal;
		SetState(State::PlayerHasBall);
		if (IsDirected())
		{
			// A round starts: the director's staged changes go in now; then its record.
			if (AiManagerComponent* ai = FindAiManager())
			{
				m_Director.OnLevelStart(*ai, *this);
			}
			OpenRound();
		}
	}

	void GameManagerComponent::HandlePlayerKick(float powerScale)
	{
		// A first-time pass while the ball is still arriving counts just like one from a standing ball.
		if (m_State == State::PlayerHasBall || m_State == State::Returning)
		{
			if (IsDirected())
			{
				RecordKick(powerScale);
			}
			BeginPass();
		}
	}

	void GameManagerComponent::HandlePlayerFake(const XMFLOAT3& velocity)
	{
		// Only with the ball at his feet, or as good as (as a kick counts). The opponents who were
		// looking find out about it when they think, a reaction time from now.
		if (m_State != State::PlayerHasBall && m_State != State::Returning)
		{
			return;
		}
		++m_Fake.Count;
		++m_Fake.OnThisBall;
		m_Fake.Time = m_Time;
		m_Fake.From = Flat(GetBallLocation());
		m_Fake.Velocity = { velocity.x, velocity.y };
		++m_FakeStats.Fakes;
	}

	void GameManagerComponent::BeginPass()
	{
		++m_PassesPlayed;
		m_HolderFriend = -1;
		m_HolderEnemy = -1;
		m_DecisionTimeLeft = 0.f;
		SetState(State::BallInPlay);
	}

	void GameManagerComponent::LoseLife(DrillMessage reason)
	{
		m_LivesLeft = std::max(m_LivesLeft - 1, 0);
		if (m_LivesLeft > 0)
		{
			ShowResult(reason, kBadColor, m_LivesLeft);
			return;
		}
		ShowResult(reason, kBadColor);

		// Out of lives: everything stops until the player asks for another run.
		StopBall();
		for (const BotSlot& slot : m_Friends)
		{
			if (BotComponent* bot = GetBot(slot))
			{
				bot->StopMoving();
			}
		}
		for (const BotSlot& slot : m_Enemies)
		{
			if (BotComponent* bot = GetBot(slot))
			{
				bot->StopMoving();
			}
		}
		SetState(State::GameOver);
	}

	// ---------------------------------------------------------------------------------------------
	// Every frame
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::Update(float deltaSeconds)
	{
		const Scene* scene = GetSceneOfOwner();
		if (scene == nullptr || !scene->IsPlaying() || !IsReady() || GetBall() == nullptr || GetPlayer() == nullptr)
		{
			return;	// nothing to run in edit mode
		}
		if (deltaSeconds <= 0.f)
		{
			// Paused (the editor's Pause, or a menu is open). The model answers in real time on its own
			// thread, so its answer is still taken; it is applied when the next level starts, as always.
			if (AiManagerComponent* ai = IsDirected() ? FindAiManager() : nullptr)
			{
				m_Director.Update(*ai, *this);
			}
			return;
		}
		m_Time += deltaSeconds;

		// The player knocks a loose ball on, but not the one he is holding. He can dash only with the ball
		// at his feet.
		GetPlayer()->KnocksBall = m_State != State::PlayerHasBall;
		GetPlayer()->CanDash = m_State == State::PlayerHasBall;
		ApplyPlayerSettings(*GetPlayer());
		AimCurvedPass(*GetPlayer(), deltaSeconds);

		if (m_State == State::InMenu)
		{
			return;
		}

		RefreshAgentTrees();
		UpdateState(deltaSeconds);
		if (m_Endless)
		{
			UpdateEndless(deltaSeconds);
		}
		if (IsDirected())
		{
			TrackRound(deltaSeconds);
			if (AiManagerComponent* ai = FindAiManager())
			{
				m_Director.Update(*ai, *this);
			}
		}
		UpdateChaser();
		if (GetAi().SolidBots)
		{
			SeparateBots();
		}
		UpdateEnemyTeamRules();
		UpdateListening();
		UpdateCrossRuns();
		UpdateBots(deltaSeconds);
		m_ForceTackleEnemy = -1;	// asked for once: the opponent has started it (or could not)
		m_ForceSneakEnemy = -1;
		UpdateSneaks();
		UpdateTackles();
		UpdateHudState(deltaSeconds);
	}

	void GameManagerComponent::RequestTackle(bool fake)
	{
		const PlayerComponent* player = GetPlayer();
		if (player == nullptr || m_State != State::PlayerHasBall)
		{
			return;
		}
		const XMFLOAT2 feet = player->GetGroundPosition();
		float best = 1.0e9f;
		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			const BotComponent* bot = GetBot(m_Enemies[(size_t)i]);
			if (bot == nullptr || !m_Enemies[(size_t)i].Active)
			{
				continue;
			}
			const XMFLOAT3& p = bot->GetOwner()->GetTransform().Position;
			const float distance = std::hypot(p.x - feet.x, p.y - feet.y);
			if (distance < best)
			{
				best = distance;
				m_ForceTackleEnemy = i;
			}
		}
		m_ForceFake = fake;
	}

	void GameManagerComponent::RequestSneak()
	{
		// The nearest opponent outside the player's view (scan included), or the nearest of all.
		const PlayerComponent* player = GetPlayer();
		if (player == nullptr || (m_State != State::PlayerHasBall && m_State != State::Returning))
		{
			return;
		}
		const XMFLOAT2 feet = player->GetGroundPosition();
		const float view = XMConvertToDegrees(player->GetYaw() + player->GetScanYaw());
		float best = 1.0e9f;
		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			const BotComponent* bot = GetBot(m_Enemies[(size_t)i]);
			if (bot == nullptr || !m_Enemies[(size_t)i].Active)
			{
				continue;
			}
			const XMFLOAT3& p = bot->GetOwner()->GetTransform().Position;
			const float off = std::fabs(WrapDegrees(XMConvertToDegrees(std::atan2(p.y - feet.y, p.x - feet.x)) - view));
			const float distance = std::hypot(p.x - feet.x, p.y - feet.y) + (off < GetAi().Sneak.LookedAtAngle ? 100000.f : 0.f);
			if (distance < best)
			{
				best = distance;
				m_ForceSneakEnemy = i;
			}
		}
	}

	void GameManagerComponent::UpdateSneaks()
	{
		// The sneaks are the opponents' to decide (FootballAi); here: who is at it (only one at a time,
		// told to the AI next frame), the counts, and the footsteps, one per footfall of its run cycle,
		// from where it is (so one behind you is heard behind you, louder as it comes).
		using football::SneakPhase;
		const football::SneakSettings& sneak = GetAi().Sneak;
		m_SneakingEnemy = -1;
		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			BotSlot& slot = m_Enemies[(size_t)i];
			BotComponent* bot = GetBot(slot);
			if (bot == nullptr || !slot.Active)
			{
				slot.SneakPhase = 0;
				slot.Fooled = false;
				continue;
			}
			const ai::Blackboard& board = bot->GetAgent().Board;
			const bool fooled = (double)board.Get<float>(football::keys::FooledUntil, -1.0e9f) > (double)m_Time;
			m_FakeStats.Fooled += fooled && !slot.Fooled ? 1 : 0;
			slot.Fooled = fooled;
			const int phase = board.Get<int>(football::keys::SneakPhase, 0);
			if (phase != 0 && m_SneakingEnemy < 0)
			{
				m_SneakingEnemy = i;
			}
			if (phase != slot.SneakPhase)
			{
				if (phase == (int)SneakPhase::Approach)
				{
					++m_SneakStats.Started;
				}
				else if (phase == (int)SneakPhase::Freeze || phase == (int)SneakPhase::Charge)
				{
					++m_SneakStats.Caught;
				}
				else if (phase == (int)SneakPhase::Poke)
				{
					++m_SneakStats.Pokes;
				}
				else if (phase == 0 && (slot.SneakPhase == (int)SneakPhase::Approach || slot.SneakPhase == (int)SneakPhase::Charge)
					&& board.Get<int>(football::keys::TacklePhase, 0) == (int)football::TacklePhase::WindUp)
				{
					++m_SneakStats.Committed;
				}
				else if (phase == 0 && slot.SneakPhase == (int)SneakPhase::Charge)
				{
					++m_SneakStats.GaveUp;
				}
				slot.SneakPhase = phase;
			}

			const int footfall = (int)(bot->GetRunPhase() / XM_PI);
			const XMFLOAT2 velocity = bot->GetVelocity();
			if (footfall != slot.Footfall && (phase == (int)SneakPhase::Approach || phase == (int)SneakPhase::Charge) && sneak.Footsteps && std::hypot(velocity.x, velocity.y) > 50.f)
			{
				SoundEvents::Post(SoundEvent::Footstep, bot->GetOwner()->GetTransform().Position, sneak.FootstepVolume);
			}
			slot.Footfall = footfall;
		}
	}

	void GameManagerComponent::SeparateBots()
	{
		// Every active bot (team-mates, opponents, the chaser) as a circle. Two passes settle a pile-up
		// of three well enough; a frame later they are pushed again if need be.
		struct Body
		{
			BotComponent* Bot;
			bool Opponent;
			bool Shielding;
		};
		std::vector<Body> bodies;
		for (const BotSlot& slot : m_Friends)
		{
			if (BotComponent* bot = GetBot(slot); bot != nullptr && slot.Active)
			{
				bodies.push_back({ bot, false, bot->GetHeldPose() == (int)football::HeldPose::Shield });
			}
		}
		for (size_t i = 0; i <= m_Enemies.size(); ++i)
		{
			const BotSlot& slot = i < m_Enemies.size() ? m_Enemies[i] : m_Chaser;
			if (BotComponent* bot = GetBot(slot); bot != nullptr && slot.Active)
			{
				bodies.push_back({ bot, true, false });
			}
		}
		for (int pass = 0; pass < 2; ++pass)
		{
			for (size_t a = 0; a < bodies.size(); ++a)
			{
				for (size_t b = a + 1; b < bodies.size(); ++b)
				{
					const XMFLOAT3& pa = bodies[a].Bot->GetOwner()->GetTransform().Position;
					const XMFLOAT3& pb = bodies[b].Bot->GetOwner()->GetTransform().Position;
					const float reach = bodies[a].Bot->GetBlockRadius() + bodies[b].Bot->GetBlockRadius();
					XMFLOAT2 normal = { pb.x - pa.x, pb.y - pa.y };	// from a to b
					const float distance = std::hypot(normal.x, normal.y);
					if (distance >= reach)
					{
						continue;
					}
					if (distance < 0.01f)
					{
						normal = { 1.f, 0.f };	// exactly on top of each other: any way apart
					}
					else
					{
						normal = { normal.x / distance, normal.y / distance };
					}
					// A team-mate shielding holds his ground against an opponent; otherwise half each.
					float shareA = 0.5f;
					if (bodies[a].Opponent != bodies[b].Opponent && (bodies[a].Shielding || bodies[b].Shielding))
					{
						shareA = bodies[a].Shielding ? 0.f : 1.f;
					}
					const float overlap = reach - distance;
					bodies[a].Bot->Nudge({ -normal.x * overlap * shareA, -normal.y * overlap * shareA });
					bodies[b].Bot->Nudge({ normal.x * overlap * (1.f - shareA), normal.y * overlap * (1.f - shareA) });
				}
			}
		}
	}

	XMFLOAT2 GameManagerComponent::SteerAround(const BotComponent& bot, const XMFLOAT2& target)
	{
		const GameObject::Id id = bot.GetOwner()->GetId();
		const XMFLOAT3& p = bot.GetOwner()->GetTransform().Position;
		const XMFLOAT2 me = { p.x, p.y };
		const XMFLOAT2 path = { target.x - me.x, target.y - me.y };
		const float length = std::hypot(path.x, path.y);
		if (length < 1.f)
		{
			m_Detours.erase(id);
			return target;
		}
		const XMFLOAT2 along = { path.x / length, path.y / length };
		const XMFLOAT2 left = { -along.y, along.x };
		constexpr float kMargin = 15.f;	// cm of air he leaves going round

		// The first bot in the way: ahead along the path, closer to it than both bodies and the margin.
		const BotComponent* blocker = nullptr;
		XMFLOAT2 blockerAt = {};
		float blockerRadius = 0.f;
		float blockerLateral = 0.f;
		float nearest = length;
		const auto consider = [&](const BotSlot& slot)
		{
			const BotComponent* other = GetBot(slot);
			if (other == nullptr || !slot.Active || other == &bot)
			{
				return;
			}
			const XMFLOAT3& q = other->GetOwner()->GetTransform().Position;
			const XMFLOAT2 at = { q.x, q.y };
			const XMFLOAT2 rel = { at.x - me.x, at.y - me.y };
			const float ahead = rel.x * along.x + rel.y * along.y;
			const float lateral = rel.x * left.x + rel.y * left.y;
			const float clear = bot.GetBlockRadius() + other->GetBlockRadius() + kMargin;
			if (ahead <= 0.f || ahead >= nearest || std::fabs(lateral) >= clear)
			{
				return;
			}
			if (std::hypot(target.x - at.x, target.y - at.y) < clear + 10.f)
			{
				return;	// he is going to stand right by him (a marker by his man): no way round that
			}
			nearest = ahead;
			blocker = other;
			blockerAt = at;
			blockerRadius = clear;
			blockerLateral = lateral;
		};
		for (const BotSlot& slot : m_Friends)
		{
			consider(slot);
		}
		for (const BotSlot& slot : m_Enemies)
		{
			consider(slot);
		}
		consider(m_Chaser);
		if (blocker == nullptr)
		{
			m_Detours.erase(id);
			return target;
		}

		// Round the side the path already leans to (the blocker on the left: pass on his right), and
		// stay on that side while it is the same bot in the way.
		const GameObject::Id blockerId = blocker->GetOwner()->GetId();
		int side = blockerLateral > 0.f ? -1 : 1;
		// One running at him: both keep to their right, so they cannot both dodge into the same gap
		// (going by the lean, two coming head-on each chose the side the other was swerving to).
		const XMFLOAT2 blockerVelocity = blocker->GetVelocity();
		if (blockerVelocity.x * along.x + blockerVelocity.y * along.y < -100.f)
		{
			side = -1;
		}
		const auto previous = m_Detours.find(id);
		if (previous != m_Detours.end() && previous->second.first == blockerId)
		{
			side = previous->second.second;
		}
		m_Detours[id] = { blockerId, side };
		const XMFLOAT2 tangent = { blockerAt.x + left.x * side * (blockerRadius + 5.f), blockerAt.y + left.y * side * (blockerRadius + 5.f) };
		// Aimed far enough ahead that he does not ease off as if arriving (BotComponent slows within 80 cm).
		XMFLOAT2 toTangent = { tangent.x - me.x, tangent.y - me.y };
		const float toTangentLength = std::max(std::hypot(toTangent.x, toTangent.y), 1.f);
		const float aim = std::max(toTangentLength, std::min(length, 150.f));
		return { me.x + toTangent.x / toTangentLength * aim, me.y + toTangent.y / toTangentLength * aim };
	}

	void GameManagerComponent::RetireChaser()
	{
		if (m_Chaser.Active)
		{
			SetBotActive(m_Chaser, false);
		}
		m_ChaserTackled = false;
		const football::ChaserSettings& chaser = GetAi().Chaser;
		m_ChaserNextSpawn = m_Time + RandomRange(chaser.RespawnDelayMin, chaser.RespawnDelayMax);
	}

	void GameManagerComponent::UpdateChaser()
	{
		// One chaser at a time, only in an ENDLESS run that is still going. It comes from behind the
		// player (never from behind the dead zone), runs him down and tackles (its tree); here it is sent
		// out, and taken away once its tackle is over or it has fallen too far behind.
		BotComponent* bot = GetBot(m_Chaser);
		const PlayerComponent* player = GetPlayer();
		const football::ChaserSettings& settings = GetAi().Chaser;
		const bool running = m_Endless && m_State != State::GameOver && m_State != State::InMenu && m_State != State::NotStarted;
		if (bot == nullptr || player == nullptr || !running || !settings.Spawn)
		{
			if (m_Chaser.Active)
			{
				RetireChaser();
			}
			return;
		}
		const XMFLOAT2 feet = player->GetGroundPosition();

		if (m_Chaser.Active)
		{
			// Its tackle is over (lunged, recovered): gone. Or it has fallen too far behind.
			const int phase = bot->GetTacklePhase();
			if (phase != 0)
			{
				m_ChaserTackled = true;
			}
			const XMFLOAT3& p = bot->GetOwner()->GetTransform().Position;
			const float behind = (feet.x - p.x) * m_RunDirection.x + (feet.y - p.y) * m_RunDirection.y;
			if (m_ChaserTackled && phase == 0)
			{
				RetireChaser();
			}
			else if (behind > settings.GiveUpDistance)
			{
				++m_ChaserStats.GaveUp;
				RetireChaser();
			}
			return;
		}

		if (m_ChaserNextSpawn >= 0.0)	// (below 0: asked for in the inspector, it comes whatever the settings say)
		{
			if (m_Time < m_ChaserNextSpawn || m_PassesCompleted < settings.AfterPasses)
			{
				return;
			}
			if (settings.Chance < 1.f && RandomRange(0.f, 1.f) >= settings.Chance)
			{
				m_ChaserNextSpawn = m_Time + RandomRange(settings.RespawnDelayMin, settings.RespawnDelayMax);
				return;	// not this time
			}
		}
		// Behind him along the run, a little to one side, inside the corridor, ahead of the zone.
		float distance = RandomRange(settings.SpawnDistanceMin, settings.SpawnDistanceMax);
		if (const DeadZoneComponent* zone = GetDeadZone())
		{
			const XMFLOAT2 normal = zone->GetDirection();
			const float gap = feet.x * normal.x + feet.y * normal.y - zone->GetPlaneDistance();
			distance = std::min(distance, std::max(gap - 100.f, 300.f));
		}
		const float side = RandomRange(-300.f, 300.f);
		XMFLOAT2 spawn = { feet.x - m_RunDirection.x * distance - m_RunDirection.y * side, feet.y - m_RunDirection.y * distance + m_RunDirection.x * side };
		if (m_HasCorridor && m_EndlessStandsShown)
		{
			ClampIntoCorridor(spawn, 200.f);
		}
		SetBotActive(m_Chaser, true);
		bot->PlaceAt(spawn, feet);
		m_Chaser.TacklePhase = 0;
		m_Chaser.TackleResolved = false;
		m_ChaserTackled = false;
		football::ResetAgent(bot->GetAgent(), football::GetChaserTree(), (int)m_Enemies.size(), (uint32_t)m_Random(), m_Time);
		bot->GetAgent().DebugName = bot->GetOwner()->GetName() + " [chaser]";
		++m_ChaserStats.Spawned;
	}

	void GameManagerComponent::StartPress(int passer)
	{
		const PlayerComponent* player = GetPlayer();
		if (player == nullptr || m_Endless)
		{
			return;
		}
		// The marker of the man who passed back, if he can get here in time; or the nearest one. Not one
		// the AI debugger has given an order.
		const float markerWithin = GetAi().Presser.MarkerWithin;
		const XMFLOAT2 feet = player->GetGroundPosition();
		int pick = -1;
		float nearest = 1.0e30f;
		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			const BotSlot& slot = m_Enemies[(size_t)i];
			BotComponent* bot = GetBot(slot);
			if (!slot.Active || bot == nullptr || bot->GetAgent().Order.IsSet())
			{
				continue;
			}
			float distance = Distance2D(GetGroundOf(slot), feet);
			if (passer >= 0 && slot.MarkedFriend == passer && distance <= markerWithin)
			{
				distance = -1.f;	// before everybody
			}
			if (distance < nearest)
			{
				nearest = distance;
				pick = i;
			}
		}
		if (pick < 0)
		{
			return;
		}

		// The men they mark now, his among them: the others share them out (TeamRules).
		m_PressMen.clear();
		for (const BotSlot& slot : m_Enemies)
		{
			if (slot.Active && slot.MarkedFriend >= 0)
			{
				m_PressMen.push_back(slot.MarkedFriend);
			}
		}
		m_Presser = pick;
		m_TeamRules.ShiftedFor = -1;
		BotSlot& slot = m_Enemies[(size_t)pick];
		if (slot.MarkedFriend >= 0 && slot.MarkedFriend == m_LastPasserFriend)
		{
			m_LastPasserFriend = -1;	// whoever takes that man over marks him as any other
		}
		m_PressLeft = slot.MarkedFriend;
		slot.MarkedFriend = -1;
		slot.CoverFriend = -1;
		slot.CoverOther = -1;
		slot.Hold = false;
		slot.StandDown = false;
		// A new tree, but the same eyes: he knows where the man he has just been marking is.
		ai::Agent& agent = GetBot(slot)->GetAgent();
		const ai::Perception senses = agent.Senses;
		football::ResetAgent(agent, football::GetPresserTree(), pick, (uint32_t)m_TeamPlayRandom(), m_Time);
		agent.Senses = senses;
		agent.DebugName = GetBot(slot)->GetOwner()->GetName() + " [presser]";
		++m_PressStats.Sent;
	}

	bool GameManagerComponent::IsPassCovered(int friendIndex) const
	{
		if (friendIndex < 0 || friendIndex >= (int)m_Friends.size())
		{
			return false;
		}
		// Within a step of the line of the pass (his reach and half a metre), anywhere along it.
		const XMFLOAT2 from = GetPlayerGround();
		const XMFLOAT2 to = GetGroundOf(m_Friends[(size_t)friendIndex]);
		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			const BotSlot& slot = m_Enemies[(size_t)i];
			if (i != m_Presser && slot.Active && GetDistanceToLine(GetGroundOf(slot), from, to) < EnemyReach + 50.f)
			{
				return true;
			}
		}
		return false;
	}

	void GameManagerComponent::RequestPresser()
	{
		if (m_State != State::PlayerHasBall || m_Endless || m_Presser >= 0)
		{
			return;
		}
		StartPress(-1);
	}

	void GameManagerComponent::UpdateTackles()
	{
		// The tackles and the sneaks' pokes are the opponents' to decide (FootballAi); winning the ball is
		// the referee's call, made here on the true positions: during a lunge (or a poke), his foot (Reach
		// beyond his body) reaches the ball, or him. Each lunge and poke is judged once.
		PlayerComponent* player = GetPlayer();
		if (player == nullptr)
		{
			return;
		}
		const AiManagerComponent& ai = GetAi();
		const float view = XMConvertToDegrees(player->GetYaw() + player->GetScanYaw());
		const XMFLOAT2 feet = player->GetGroundPosition();
		const XMFLOAT3 ball = GetBallLocation();
		// The layout's opponents, then the ENDLESS chaser (index m_Enemies.size(), as in the AI's snapshot).
		const int count = (int)m_Enemies.size() + 1;
		for (int i = 0; i < count; ++i)
		{
			const bool chaser = i == (int)m_Enemies.size();
			BotSlot& slot = chaser ? m_Chaser : m_Enemies[(size_t)i];
			const BotComponent* bot = GetBot(slot);
			const int phase = (bot != nullptr && slot.Active) ? bot->GetTacklePhase() : 0;
			const XMFLOAT3 position = bot != nullptr ? bot->GetOwner()->GetTransform().Position : XMFLOAT3{ 0.f, 0.f, 0.f };
			using football::TacklePhase;
			if (phase != slot.TacklePhase)
			{
				if (phase == (int)TacklePhase::WindUp)
				{
					// The tell you can hear: studs in the grass, from where he is (behind you, if he is).
					SoundEvents::Post(SoundEvent::Scuff, position, 1.f);
					++m_TackleStats.Crouches;
					if (chaser)
					{
						++m_ChaserStats.Tackles;
					}
					else if (i == m_Presser)
					{
						++m_PressStats.Tackles;
					}
				}
				else if (phase == (int)TacklePhase::FakeRise)
				{
					++m_TackleStats.Fakes;
				}
				else if (phase == (int)TacklePhase::Lunge || phase == (int)TacklePhase::Steal)
				{
					slot.TackleResolved = false;
				}
				if (slot.TacklePhase == (int)TacklePhase::Lunge && !slot.TackleResolved)
				{
					++m_TackleStats.Missed;
					if (chaser)
					{
						++m_ChaserStats.Missed;
					}
					else if (i == m_Presser)
					{
						++m_PressStats.Missed;
					}
				}
				else if (slot.TacklePhase == (int)TacklePhase::Steal && !slot.TackleResolved)
				{
					++m_SneakStats.Missed;
				}
				slot.TacklePhase = phase;
			}
			const bool poke = phase == (int)TacklePhase::Steal;
			if ((phase != (int)TacklePhase::Lunge && !poke) || slot.TackleResolved || m_State != State::PlayerHasBall)
			{
				continue;
			}
			const float reach = poke ? ai.Sneak.Reach : ai.Tackles.Reach;
			const float toBall = std::hypot(ball.x - position.x, ball.y - position.y);
			const float toPlayer = std::hypot(feet.x - position.x, feet.y - position.y);
			const bool reaches = toBall < BotComponent::kCapsuleRadius + reach
				|| toPlayer < BotComponent::kCapsuleRadius + player->CapsuleRadius + 0.5f * reach;
			if (!reaches)
			{
				continue;
			}
			slot.TackleResolved = true;
			if (player->IsInvulnerable())
			{
				++(poke ? m_SneakStats.Dodged : m_TackleStats.Dodged);
				if (chaser)
				{
					++m_ChaserStats.Dodged;
				}
				else if (i == m_Presser)
				{
					++m_PressStats.Dodged;
				}
				continue;
			}
			// How far from where the player looks (scan included) he is.
			const float toTackler = XMConvertToDegrees(std::atan2(position.y - feet.y, position.x - feet.x));
			const float off = std::fabs(WrapDegrees(toTackler - view));
			if (poke)
			{
				// A poke the player sees coming misses: he shields the ball. The opponent went by what he
				// saw a reaction time ago; the player only has to have turned in time.
				if (ai.Sneak.SeenStealsFail && off < ai.Sneak.LookedAtAngle)
				{
					++m_SneakStats.Shielded;
					SoundEvents::Post(SoundEvent::Touch, ball, 0.3f);
					continue;
				}
				++m_SneakStats.Won;
				WinBallForEnemy(i, DrillMessage::Stolen, 0.6f);
				break;
			}

			// Won: like an interception, it costs a life and he has the ball. "From behind" if the player
			// was looking more than 100 degrees away from him: the tackle he did not see coming.
			++m_TackleStats.Won;
			if (chaser)
			{
				++m_ChaserStats.Won;
			}
			else if (i == m_Presser)
			{
				++m_PressStats.Won;
			}
			WinBallForEnemy(i, off > 100.f ? DrillMessage::TackledFromBehind : DrillMessage::Tackled, 1.f);
			break;
		}
	}

	void GameManagerComponent::WinBallForEnemy(int enemy, DrillMessage reason, float shake)
	{
		PlayerComponent* player = GetPlayer();
		SoundEvents::Post(SoundEvent::Tackle, GetBallLocation(), shake);
		if (player != nullptr)
		{
			player->Shake(shake);
		}
		StopBall();
		if (enemy >= (int)m_Enemies.size())
		{
			// The chaser: a life, and it is gone; the run goes on with the ball back at his feet.
			m_HolderEnemy = -1;
			LoseLife(reason);
			RetireChaser();
			if (m_State != State::GameOver)
			{
				RecentrePlay(-1, -1);
				LayoutBots(-1, -1);
				GiveBallToPlayer(true);
			}
			return;
		}
		m_HolderEnemy = enemy;
		LoseLife(reason);
		if (m_State != State::GameOver)
		{
			RecentrePlay(-1, m_HolderEnemy);
			LayoutBots(-1, m_HolderEnemy);
			SetState(State::BotHasBall);
		}
	}

	void GameManagerComponent::UpdateState(float deltaSeconds)
	{
		m_StateTime += deltaSeconds;

		const XMFLOAT3 ball = GetBallLocation();
		const XMFLOAT3 ballVelocity = GetBallVelocity();
		const XMFLOAT2 player = GetPlayerGround();
		const float ballSpeed = std::hypot(ballVelocity.x, ballVelocity.y);
		const float ballToPlayer = Distance2D(Flat(ball), player);

		switch (m_State)
		{
		case State::PlayerHasBall:
		{
			// On the clock. Hold on to it too long and it costs a life.
			m_DecisionTimeLeft -= deltaSeconds;
			if (m_DecisionTimeLeft <= 0.f)
			{
				LoseLife(DrillMessage::TooSlow);
				if (m_State != State::GameOver)
				{
					RecentrePlay(-1, -1);
					LayoutBots(-1, -1);
					GiveBallToPlayer(false);	// he still has it
				}
				break;
			}
			// Under control: held in front of his feet, going where he goes (a dash included). Only a kick releases it.
			HoldBall(deltaSeconds);
			break;
		}

		case State::BallInPlay:
		{
			// First bot within reach of the ball gets it. A ball flying over a head does not count.
			const bool ballLow = ball.z < 220.f;
			const float friendReach = IsMovingLevel() ? FriendlyReach : FriendlyReachStanding;

			int bestFriend = -1;
			float bestFriendMargin = 0.f;
			for (int i = 0; i < (int)m_Friends.size(); ++i)
			{
				if (!m_Friends[(size_t)i].Active)
				{
					continue;	// not in this mode's team
				}
				const float margin = friendReach - Distance2D(Flat(ball), GetGroundOf(m_Friends[(size_t)i]));
				if (margin > bestFriendMargin)
				{
					bestFriendMargin = margin;
					bestFriend = i;
				}
			}

			int bestEnemy = -1;
			for (int i = 0; i < (int)m_Enemies.size(); ++i)
			{
				// Within reach is not enough: it has to know the ball is coming, by seeing it, or by
				// reacting to it close to its path (its tree decided that). A pass played while its
				// marker was looking over his shoulder gets past him, unless it goes right by him.
				const BotSlot& enemy = m_Enemies[(size_t)i];
				if (enemy.Active && Distance2D(Flat(ball), GetGroundOf(enemy)) < EnemyReach && IsAwareOfBall(enemy))
				{
					bestEnemy = i;
					break;
				}
			}
			if (bestEnemy < 0 && m_Presser >= 0 && m_Enemies[(size_t)m_Presser].Active)
			{
				// The one who takes the player on stands right in front of him: a pass into his body stops
				// there, however late he sees it coming. (Along the ball's way since the last frame.)
				const BallComponent* passed = GetBall();
				const float width = BotComponent::kCapsuleRadius + (passed != nullptr ? passed->GetWorldRadius() : 11.f);
				const XMFLOAT2 body = GetGroundOf(m_Enemies[(size_t)m_Presser]);
				const XMFLOAT2 before = { ball.x - ballVelocity.x * deltaSeconds, ball.y - ballVelocity.y * deltaSeconds };
				if (ballLow && GetDistanceToLine(body, before, Flat(ball)) < width)
				{
					bestEnemy = m_Presser;
					++m_PressStats.Blocked;
				}
			}

			if (ballLow && bestEnemy >= 0)
			{
				// Intercepted: costs a life. The opponent gives it back, and everybody else moves.
				SoundEvents::Post(SoundEvent::Touch, ball, ballSpeed / 1500.f);
				StopBall();
				m_HolderEnemy = bestEnemy;
				LoseLife(DrillMessage::Intercepted);
				if (m_State != State::GameOver)
				{
					RecentrePlay(-1, m_HolderEnemy);
					LayoutBots(-1, m_HolderEnemy);
					SetState(State::BotHasBall);
				}
			}
			else if (ballLow && bestFriend >= 0)
			{
				// Received. Everybody except the receiver takes up new positions straight away.
				SoundEvents::Post(SoundEvent::Touch, ball, ballSpeed / 1500.f);
				StopBall();
				++m_PassesCompleted;
				m_UpgradeDue = HasUpgrades() && m_Upgrades.CountPass(Upgrades);
				m_HolderFriend = bestFriend;
				ShowResult(DrillMessage::PassCompleted, kGoodColor);
				RecentrePlay(m_HolderFriend, -1);
				LayoutBots(m_HolderFriend, -1);
				SetState(State::BotHasBall);
			}
			else if (m_StateTime > 7.f || (m_StateTime > 1.f && ballSpeed < 40.f))
			{
				// Nobody got it: a wasted pass, so it costs a life too.
				LoseLife(DrillMessage::NobodyGotIt);
				if (m_State != State::GameOver)
				{
					// The ball is out on the pitch somewhere, so this is the one time it has to be fetched.
					RecentrePlay(-1, -1);
					LayoutBots(-1, -1);
					GiveBallToPlayer(true);
				}
			}
			break;
		}

		case State::BotHasBall:
		{
			// An upgrade is due: a moment after the pass arrived, so that is seen first.
			if (m_UpgradeDue && m_StateTime > std::min(0.4f, 0.5f * HoldTime))
			{
				OfferUpgrades();
			}

			// The passer swings his leg so the foot meets the ball when it leaves (BotComponent::PlayKick).
			if (!m_HolderKickStarted && m_StateTime > HoldTime - BotComponent::kKickStrikeTime)
			{
				const BotSlot* holder = m_HolderFriend >= 0 ? &m_Friends[(size_t)m_HolderFriend]
					: (m_HolderEnemy >= 0 ? &m_Enemies[(size_t)m_HolderEnemy] : nullptr);
				if (BotComponent* bot = holder != nullptr ? GetBot(*holder) : nullptr)
				{
					bot->PlayKick();
				}
				m_HolderKickStarted = true;
			}

			// A moment to control it, then back to the player along the ground.
			if (m_StateTime > HoldTime)
			{
				XMFLOAT2 target = player;
				XMFLOAT2 toPlayer = { target.x - ball.x, target.y - ball.y };
				float distance = std::hypot(toPlayer.x, toPlayer.y);
				float passSpeed = GetReturnPassSpeed(distance);

				// ENDLESS: the player keeps moving, so the pass is played to where he will be when it
				// arrives (a lead pass), not to where he is. The travel time depends on the distance and
				// the distance on the aim point, so a few rounds settle both.
				const BallComponent* rollingBall = GetBall();
				const PlayerComponent* receiver = GetPlayer();
				if (m_Endless && rollingBall != nullptr && receiver != nullptr)
				{
					const XMFLOAT3 playerVelocity = receiver->GetVelocity();
					for (int round = 0; round < 3 && distance > 1.f; ++round)
					{
						const float speedThere = rollingBall->GetSpeedAfter(passSpeed, distance);
						const float travelTime = rollingBall->GetRollTime(passSpeed, speedThere);
						target = { player.x + playerVelocity.x * travelTime, player.y + playerVelocity.y * travelTime };
						toPlayer = { target.x - ball.x, target.y - ball.y };
						distance = std::hypot(toPlayer.x, toPlayer.y);
						passSpeed = GetReturnPassSpeed(distance);
					}
				}

				if (distance > 1.f)
				{
					// The marker of this team-mate gets back into the lane once the ball is past (UpdateBots).
					m_LastPasserFriend = m_HolderFriend;
					// Or, enough passes into the run, he leaves him and goes for the player.
					const football::PresserSettings& presser = GetAi().Presser;
					if (!m_Endless && presser.Enabled && m_HolderFriend >= 0 && m_PassesCompleted >= std::max(presser.AfterPasses, 1)
						&& std::uniform_real_distribution<float>(0.f, 1.f)(m_TeamPlayRandom) < presser.Chance)
					{
						StartPress(m_HolderFriend);
					}
					if (BallComponent* ballComponent = GetBall())
					{
						ballComponent->LaunchAlongGround({ toPlayer.x / distance * passSpeed, toPlayer.y / distance * passSpeed, 0.f });
						SoundEvents::Post(SoundEvent::Kick, ball, passSpeed / 3600.f);
					}
				}
				SetState(State::Returning);
			}
			break;
		}

		case State::Returning:
		{
			// The pass arrives: the player takes it under control where it is (HoldBall eases it the
			// last few centimetres) and the clock starts again. A first-time pass is HandlePlayerKick.
			if (ballToPlayer < 170.f)
			{
				SoundEvents::Post(SoundEvent::Touch, ball, ballSpeed / 1500.f);
				GiveBallToPlayer(false);
			}
			else if (m_StateTime > 6.f || (m_StateTime > 1.f && ballSpeed < 40.f))
			{
				// A return pass that fell short is not the player's fault. Close by he just takes it;
				// from further away it is brought to him.
				GiveBallToPlayer(ballToPlayer > 350.f);
			}
			break;
		}

		case State::GameOver:
		{
			if (Input::Get().WasKeyPressed(kRestartKey))
			{
				RestartDrill();	// an ENDLESS run starts again from where the player stands
			}
			break;
		}

		default:
			break;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// ENDLESS
	// ---------------------------------------------------------------------------------------------

	DeadZoneComponent* GameManagerComponent::GetDeadZone() const
	{
		const Scene* scene = GetSceneOfOwner();
		GameObject* object = scene != nullptr ? scene->Find(DeadZone) : nullptr;
		return object != nullptr ? object->GetComponent<DeadZoneComponent>() : nullptr;
	}

	void GameManagerComponent::StartFromMenu()
	{
		m_Endless = false;
		m_FreePlay = false;
		RestartDrill();
	}

	void GameManagerComponent::StartEndless()
	{
		if (GetDeadZone() == nullptr)
		{
			GE_LOG("ENDLESS needs a Dead Zone: GameObject > Dead Zone, then set the Game Manager's Dead zone slot.");
			return;
		}
		m_Endless = true;
		m_FreePlay = false;
		RestartDrill();
	}

	void GameManagerComponent::BeginEndlessRun()
	{
		DeadZoneComponent* zone = GetDeadZone();
		PlayerComponent* player = GetPlayer();
		if (zone == nullptr || player == nullptr)
		{
			m_Endless = false;
			return;
		}
		// Forward is the way the player faces when the run starts; the zone starts StartDistance behind him.
		m_RunOrigin = player->GetGroundPosition();
		m_RunDirection = { std::cos(player->GetYaw()), std::sin(player->GetYaw()) };

		// Between stands, the run can only go along them: the way along them nearer to his facing.
		if (EndlessStands)
		{
			BuildStandRows();
		}
		ShowEndlessStands(EndlessStands && !m_StandRows.empty());
		if (m_EndlessStandsShown)
		{
			const float along = m_RunDirection.x * m_StandAxis.x + m_RunDirection.y * m_StandAxis.y;
			m_RunDirection = along >= 0.f ? m_StandAxis : XMFLOAT2{ -m_StandAxis.x, -m_StandAxis.y };
			XMFLOAT2 origin = m_RunOrigin;
			ClampIntoCorridor(origin, 300.f);
			m_RunOrigin = origin;
			UpdateEndlessStands();
		}

		m_RunBest = 0.f;
		zone->GetOwner()->SetActive(true);
		zone->BeginRun(m_RunOrigin, m_RunDirection, -zone->StartDistance);
		player->ClampToArea = false;
		player->ClampToCorridor = m_EndlessStandsShown && m_HasCorridor;
		player->CorridorSide = m_StandSide;
		player->CorridorCentre = m_CorridorCentre;
		player->CorridorHalfWidth = m_CorridorHalfWidth - kBarrierThickness;
	}

	void GameManagerComponent::UpdateEndless(float deltaSeconds)
	{
		// The stands follow and the ball stays out of them, game over or not (the stands are still there).
		if (m_EndlessStandsShown)
		{
			UpdateEndlessStands();
			KeepBallInCorridor();
		}

		DeadZoneComponent* zone = GetDeadZone();
		if (zone == nullptr || m_State == State::GameOver)
		{
			return;
		}

		// The zone moves on at its own speed, and so do everybody's places, so the team keeps the same
		// shape ahead of it. Bots walk after their places (UpdateBots).
		zone->Advance(deltaSeconds);
		const XMFLOAT2 step = { m_RunDirection.x * zone->Speed * deltaSeconds, m_RunDirection.y * zone->Speed * deltaSeconds };
		for (std::vector<BotSlot>* team : { &m_Friends, &m_Enemies })
		{
			for (BotSlot& slot : *team)
			{
				slot.Home.x += step.x;
				slot.Home.y += step.y;
			}
		}

		const XMFLOAT2 player = GetPlayerGround();
		const float progress = (player.x - m_RunOrigin.x) * m_RunDirection.x + (player.y - m_RunOrigin.y) * m_RunDirection.y;
		m_RunBest = std::max(m_RunBest, progress);

		// Touching the zone ends the run at once, lives or not.
		if (zone->GetGap(player) <= 0.f)
		{
			m_LivesLeft = 0;
			ShowResult(DrillMessage::CaughtByZone, kBadColor);
			m_Hud.CaughtByZone = true;
			StopBall();
			for (std::vector<BotSlot>* team : { &m_Friends, &m_Enemies })
			{
				for (const BotSlot& slot : *team)
				{
					if (BotComponent* bot = GetBot(slot))
					{
						bot->StopMoving();
					}
				}
			}
			zone->StopRun();
			SetState(State::GameOver);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// ENDLESS stands: the scene's stands, repeated along the run
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::BuildStandRows()
	{
		Scene* scene = GetSceneOfOwner();
		if (m_StandsBuilt || scene == nullptr)
		{
			return;
		}
		m_StandsBuilt = true;
		m_StandRows.clear();
		m_HasCorridor = false;

		// The stands: active objects with seats. The first one decides the axis; stands at an angle to
		// it (behind a goal, say) are left as they are.
		std::vector<GameObject::Id> originals;
		for (const std::unique_ptr<GameObject>& object : scene->GetObjects())
		{
			const MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
			if (object->IsActive() && renderer != nullptr && renderer->FindPart(prefab::kSeatsPart) != nullptr)
			{
				originals.push_back(object->GetId());
			}
		}
		// Enough copies for the span, behind .. ahead.
		const float length = prefab::GetStandLength();
		const int copies = (int)std::ceil((StandsAhead + StandsBehind) / length) + 1;
		for (const GameObject::Id id : originals)
		{
			const GameObject* original = scene->Find(id);
			const Transform& transform = original->GetTransform();
			// A stand runs along its local Y: that is (-sin yaw, cos yaw) in the world.
			const float yaw = XMConvertToRadians(transform.Yaw);
			const XMFLOAT2 axis = { -std::sin(yaw), std::cos(yaw) };
			if (m_StandRows.empty())
			{
				m_StandAxis = axis;
				m_StandSide = { -axis.y, axis.x };
			}
			else if (std::fabs(axis.x * m_StandAxis.x + axis.y * m_StandAxis.y) < 0.98f)
			{
				continue;
			}

			StandRow row;
			row.Original = id;
			row.Side = transform.Position.x * m_StandSide.x + transform.Position.y * m_StandSide.y;
			row.Along = transform.Position.x * m_StandAxis.x + transform.Position.y * m_StandAxis.y;
			row.Yaw = transform.Yaw;
			for (int i = 0; i < copies; ++i)
			{
				// A copy without its end walls; end to end, the copies make one long stand.
				GameObject* copy = scene->Duplicate(id);
				if (copy == nullptr)
				{
					break;
				}
				if (MeshRenderer* renderer = copy->GetComponent<MeshRenderer>())
				{
					std::erase_if(renderer->Parts, [](const MeshPart& part) { return part.Name == prefab::kStandEndsPart; });
				}
				copy->SetActive(false);
				row.Copies.push_back(copy->GetId());
			}
			m_StandRows.push_back(std::move(row));
		}

		// Stands on both sides: the corridor is the ground between their fronts.
		if (m_StandRows.size() >= 2)
		{
			float low = m_StandRows[0].Side;
			float high = low;
			for (const StandRow& row : m_StandRows)
			{
				low = std::min(low, row.Side);
				high = std::max(high, row.Side);
			}
			if (high - low > 1000.f)
			{
				m_HasCorridor = true;
				m_CorridorCentre = 0.5f * (low + high);
				m_CorridorHalfWidth = 0.5f * (high - low);
			}
		}
		if (!m_StandRows.empty())
		{
			GE_LOG("ENDLESS: %zu stand(s) x %d copies along the run%s", m_StandRows.size(), copies,
				m_HasCorridor ? ", grass only between them" : "");
		}
	}

	void GameManagerComponent::ShowEndlessStands(bool endless)
	{
		Scene* scene = GetSceneOfOwner();
		if (scene == nullptr || endless == m_EndlessStandsShown)
		{
			return;
		}
		m_EndlessStandsShown = endless && !m_StandRows.empty();
		for (const StandRow& row : m_StandRows)
		{
			if (GameObject* original = scene->Find(row.Original))
			{
				original->SetActive(!m_EndlessStandsShown);
			}
			for (const GameObject::Id id : row.Copies)
			{
				if (GameObject* copy = scene->Find(id))
				{
					copy->SetActive(m_EndlessStandsShown);
				}
			}
		}
	}

	void GameManagerComponent::UpdateEndlessStands()
	{
		Scene* scene = GetSceneOfOwner();
		if (scene == nullptr)
		{
			return;
		}
		// A treadmill: copy n of a row covers [Along + (n - 1/2) L, Along + (n + 1/2) L]. The copies show
		// the K slots from just behind the player to well ahead of him, and slot n goes to copy n mod K,
		// so as he moves on, the copy that falls out of range behind (StandsBehind back) reappears at the
		// far end in front. Nothing is created or destroyed during the run.
		const XMFLOAT2 player = GetPlayerGround();
		const float playerAlong = player.x * m_StandAxis.x + player.y * m_StandAxis.y;
		const float length = prefab::GetStandLength();

		// The slots towards the run's back get StandsBehind, the ones towards its front StandsAhead.
		const bool forward = m_RunDirection.x * m_StandAxis.x + m_RunDirection.y * m_StandAxis.y >= 0.f;
		const float from = forward ? playerAlong - StandsBehind : playerAlong - StandsAhead;
		const float span = StandsAhead + StandsBehind;
		for (const StandRow& row : m_StandRows)
		{
			const int total = (int)row.Copies.size();
			const int count = std::min(total, (int)std::ceil(span / length) + 1);
			if (count <= 0)
			{
				continue;
			}
			// The copies this span does not need are hidden.
			for (int k = count; k < total; ++k)
			{
				if (GameObject* spare = scene->Find(row.Copies[(size_t)k]))
				{
					spare->SetActive(false);
				}
			}
			const int first = (int)std::floor((from - row.Along) / length + 0.5f);
			for (int k = 0; k < count; ++k)
			{
				const int slot = first + k;
				const int index = ((slot % count) + count) % count;
				GameObject* copy = scene->Find(row.Copies[(size_t)index]);
				if (copy == nullptr)
				{
					continue;
				}
				copy->SetActive(true);
				const float along = row.Along + (float)slot * length;
				Transform& transform = copy->GetTransform();
				transform.Position = { m_StandAxis.x * along + m_StandSide.x * row.Side, m_StandAxis.y * along + m_StandSide.y * row.Side, 0.f };
				transform.Yaw = row.Yaw;
			}
		}
	}

	bool GameManagerComponent::GetEndlessCorridor(XMFLOAT2& side, float& centre, float& halfWidth) const
	{
		if (!m_EndlessStandsShown || !m_HasCorridor || !IsEndlessField())
		{
			return false;
		}
		side = m_StandSide;
		centre = m_CorridorCentre;
		halfWidth = m_CorridorHalfWidth;
		return true;
	}

	bool GameManagerComponent::GetRunHeading(float& degrees) const
	{
		if (!IsEndlessRun())
		{
			return false;
		}
		// Set when the run starts and kept, so whatever follows it (the sun) never moves during a run.
		degrees = XMConvertToDegrees(std::atan2(m_RunDirection.y, m_RunDirection.x));
		return true;
	}

	void GameManagerComponent::ClampIntoCorridor(XMFLOAT2& point, float margin) const
	{
		if (!m_EndlessStandsShown || !m_HasCorridor)
		{
			return;
		}
		const float across = point.x * m_StandSide.x + point.y * m_StandSide.y - m_CorridorCentre;
		const float limit = std::max(m_CorridorHalfWidth - kBarrierThickness - margin, 0.f);
		const float clamped = std::clamp(across, -limit, limit);
		point.x += (clamped - across) * m_StandSide.x;
		point.y += (clamped - across) * m_StandSide.y;
	}

	void GameManagerComponent::KeepBallInCorridor()
	{
		BallComponent* ball = GetBall();
		if (ball == nullptr || !m_HasCorridor)
		{
			return;
		}
		Transform& transform = ball->GetOwner()->GetTransform();
		const float across = transform.Position.x * m_StandSide.x + transform.Position.y * m_StandSide.y - m_CorridorCentre;
		const float limit = m_CorridorHalfWidth - kBarrierThickness - ball->GetWorldRadius();
		if (std::fabs(across) <= limit)
		{
			return;
		}
		// Back to the barrier's face, and the part of its speed into the barrier turned round (a dead
		// bounce: concrete, at an angle).
		const float sign = across > 0.f ? 1.f : -1.f;
		const float push = across - sign * limit;
		transform.Position.x -= push * m_StandSide.x;
		transform.Position.y -= push * m_StandSide.y;
		const float into = ball->Velocity.x * m_StandSide.x * sign + ball->Velocity.y * m_StandSide.y * sign;
		if (into > 0.f)
		{
			ball->Velocity.x -= 1.5f * into * m_StandSide.x * sign;
			ball->Velocity.y -= 1.5f * into * m_StandSide.y * sign;
			SoundEvents::Post(SoundEvent::Bounce, transform.Position, std::clamp(into / 1000.f, 0.f, 1.f));
		}
	}

	float GameManagerComponent::GetReturnPassSpeed(float distance) const
	{
		// Firmer the further it has to go, and firmer still on the later levels. Never so soft that the
		// grass stops it before it gets to the player: the speed that still arrives at 300 cm/s (times
		// the level's scale) is found by halving the interval 24 times.
		const float returnScale = GetReturnPassScale();
		float passSpeed = std::clamp(distance * 0.8f + 500.f, 900.f, 2400.f) * returnScale;
		if (const BallComponent* ballComponent = GetBall())
		{
			const float arrivalSpeed = 300.f * returnScale;
			float low = arrivalSpeed;
			float high = 6000.f;
			for (int iteration = 0; iteration < 24; ++iteration)
			{
				const float mid = 0.5f * (low + high);
				if (ballComponent->GetRollDistance(mid, arrivalSpeed) < distance)
				{
					low = mid;
				}
				else
				{
					high = mid;
				}
			}
			passSpeed = std::max(passSpeed, high);
		}
		return passSpeed;
	}

	void GameManagerComponent::UpdateHudState(float deltaSeconds)
	{
		const int level = GetLevel();
		m_Hud.Active = true;
		m_Hud.FreePlay = m_FreePlay;
		m_Hud.GameOver = m_State == State::GameOver;
		m_Hud.Level = level;
		m_Hud.EndlessLevel = IsEndlessLevel();
		m_Hud.LivesLeft = m_LivesLeft;
		m_Hud.MaxLives = GetStartLives();
		m_Hud.PassesPlayed = m_PassesPlayed;
		m_Hud.PassesCompleted = m_PassesCompleted;
		m_Hud.OnTheClock = m_State == State::PlayerHasBall;
		m_Hud.DecisionTimeLeft = std::max(m_DecisionTimeLeft, 0.f);
		m_Hud.DecisionTimeTotal = std::max(m_DecisionTimeTotal, 0.01f);
		m_Hud.EndlessRun = m_Endless;
		if (m_Endless)
		{
			m_Hud.DistanceMeters = m_RunBest / 100.f;
			if (const DeadZoneComponent* zone = GetDeadZone())
			{
				m_Hud.ZoneGapMeters = std::max(zone->GetGap(GetPlayerGround()), 0.f) / 100.f;
			}
		}
		m_Hud.UpgradeIn = 0;
		for (int i = 0; i < football::kUpgradeCount && m_Hud.UpgradeIn == 0 && HasUpgrades(); ++i)
		{
			if (m_Upgrades.CanDraw((football::Upgrade)i, Upgrades))
			{
				m_Hud.UpgradeIn = m_Upgrades.GetPassesLeft(Upgrades);
			}
		}
		if (m_Hud.ResultMessageTimeLeft > 0.f)
		{
			m_Hud.ResultMessageTimeLeft = std::max(m_Hud.ResultMessageTimeLeft - deltaSeconds, 0.f);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Layout: AFootballDrillManager::LayoutBots, the same maths
	// ---------------------------------------------------------------------------------------------

	XMFLOAT2 GameManagerComponent::GetPlayerSpot() const
	{
		return UsesFormation() ? football::GetFormationPlace(PlayerPlace).At : XMFLOAT2{ 0.f, 0.f };
	}

	void GameManagerComponent::RecentrePlay(int keepFriend, int keepEnemy)
	{
		PlayerComponent* player = GetPlayer();
		if (m_Endless || !RecentreOnLayout || player == nullptr)
		{
			return;
		}
		const XMFLOAT2 from = GetPlayerGround();
		const XMFLOAT2 spot = GetPlayerSpot();
		if (Distance2D(from, spot) <= std::max(RecentreBeyond, 1.f))
		{
			return;
		}
		// To the centre spot (or his place in the formation); or, when the bot with the ball is so far from him that the same offset would
		// put that bot off the pitch (into the stand on the other side), as near to it as keeps him on.
		GameObject* kept = nullptr;
		if (keepFriend >= 0 && keepFriend < (int)m_Friends.size())
		{
			BotComponent* bot = GetBot(m_Friends[(size_t)keepFriend]);
			kept = bot != nullptr ? bot->GetOwner() : nullptr;
		}
		else if (keepEnemy >= 0 && keepEnemy < (int)m_Enemies.size())
		{
			BotComponent* bot = GetBot(m_Enemies[(size_t)keepEnemy]);
			kept = bot != nullptr ? bot->GetOwner() : nullptr;
		}
		XMFLOAT2 to = spot;
		if (kept != nullptr)
		{
			const XMFLOAT3& position = kept->GetTransform().Position;
			const XMFLOAT2 away = { position.x - from.x, position.y - from.y };
			const XMFLOAT2 half = player->AreaHalfSize;
			to.x = std::clamp(spot.x, -half.x - away.x, half.x - away.x);
			to.y = std::clamp(spot.y, -half.y - away.y, half.y - away.y);
		}
		const XMFLOAT2 offset = { to.x - from.x, to.y - from.y };

		// The same offset for everything that stays, and nobody turns or loses his speed: from the
		// player's eyes they have not moved. Everybody else gets a new place right after this.
		auto shift = [&offset](GameObject* object)
		{
			if (object != nullptr)
			{
				XMFLOAT3& position = object->GetTransform().Position;
				position.x += offset.x;
				position.y += offset.y;
			}
		};
		shift(player->GetOwner());
		if (BallComponent* ball = GetBall())
		{
			const XMFLOAT3 center = GetBallLocation();
			ball->TeleportTo({ center.x + offset.x, center.y + offset.y, center.z });
		}
		shift(kept);
	}

	void GameManagerComponent::LayoutBots(int keepFriend, int keepEnemy)
	{
		Scene* scene = GetSceneOfOwner();
		const PlayerComponent* playerComponent = GetPlayer();
		if (scene == nullptr || playerComponent == nullptr || m_Friends.empty())
		{
			return;
		}

		// New places: nobody takes the player on any more, and a fake pass is forgotten.
		m_Presser = -1;
		m_PressMen.clear();
		m_PressLeft = -1;
		m_Fake.Time = -1.0e9;

		// Everything is laid out around the player, relative to where he is looking now.
		const XMFLOAT2 player = GetPlayerGround();
		// ENDLESS: the places open along the run direction, not the way the player looks.
		const float baseYaw = m_Endless ? XMConvertToDegrees(std::atan2(m_RunDirection.y, m_RunDirection.x)) : XMConvertToDegrees(playerComponent->GetYaw());
		const bool zones = m_Endless ? EndlessZoneLayout : ZoneLayout;
		const float spreadHalfAngle = m_Endless ? EndlessSpreadHalfAngle : SpreadHalfAngle;
		const DeadZoneComponent* zone = m_Endless ? GetDeadZone() : nullptr;
		const XMFLOAT2 ballGround = Flat(GetBallLocation());
		const int numFriends = std::min(m_RunFriends, (int)m_Friends.size());

		// One direction per team-mate (a zone, or a place in the fan), shuffled.
		float jitter = 0.f;
		std::vector<float> angles = MakeLayoutAngles(numFriends, zones, spreadHalfAngle, jitter);

		// The team-mate with the ball keeps his place. Leave out the direction he is nearest to, and keep
		// the others clear of him.
		std::vector<XMFLOAT2> placed;
		if (keepFriend >= 0 && keepFriend < numFriends)
		{
			BotSlot& kept = m_Friends[(size_t)keepFriend];
			if (const GameObject* object = scene->Find(kept.Id))
			{
				kept.Home = { object->GetTransform().Position.x, object->GetTransform().Position.y };
			}
			placed.push_back(kept.Home);
			const float keptAngle = WrapDegrees(XMConvertToDegrees(std::atan2(kept.Home.y - player.y, kept.Home.x - player.x)) - baseYaw);
			size_t nearest = 0;
			for (size_t i = 1; i < angles.size(); ++i)
			{
				if (std::fabs(WrapDegrees(angles[i] - keptAngle)) < std::fabs(WrapDegrees(angles[nearest] - keptAngle)))
				{
					nearest = i;
				}
			}
			if (!angles.empty())
			{
				angles.erase(angles.begin() + (ptrdiff_t)nearest);
			}
		}

		// The formation: where each place is seen from the player's own (the whole team moves with him if
		// he is not quite on it). The one with the ball counts as filling the place nearest to him.
		// More team-mates than places: the rest use the directions above.
		std::vector<XMFLOAT2> formation;
		std::vector<football::Line> lines;	// ... and the line of each
		if (UsesFormation())
		{
			const XMFLOAT2 own = football::GetFormationPlace(PlayerPlace).At;
			auto fromPlayer = [&own](int place)
			{
				const XMFLOAT2 at = football::GetFormationPlace(place).At;
				return XMFLOAT2{ at.x - own.x, at.y - own.y };
			};
			int keptPlace = -1;
			if (!placed.empty())
			{
				float nearest = 1.0e9f;
				for (int place = 0; place < football::kFormationPlaces; ++place)
				{
					const XMFLOAT2 offset = fromPlayer(place);
					const float distance = Distance2D(placed.front(), { player.x + offset.x, player.y + offset.y });
					if (place != PlayerPlace && distance < nearest)
					{
						nearest = distance;
						keptPlace = place;
					}
				}
				m_Friends[(size_t)keepFriend].InLine = football::GetFormationPlace(keptPlace).InLine;
			}
			for (const int place : football::PickTeamMatePlaces(PlayerPlace, numFriends, keptPlace, [this](int low, int high) { return RandomInt(low, high); }))
			{
				XMFLOAT2 offset = fromPlayer(place);
				const float distance = std::max(std::hypot(offset.x, offset.y), 1.f);
				const float scale = std::min(FormationMaxDistance / distance, 1.f);
				formation.push_back({ offset.x * scale, offset.y * scale });
				lines.push_back(football::GetFormationPlace(place).InLine);
			}
		}
		const XMFLOAT2 pitchHalf = { playerComponent->AreaHalfSize.x - 400.f, playerComponent->AreaHalfSize.y - 400.f };

		size_t nextPlace = 0;
		size_t nextAngle = 0;
		for (int i = 0; i < numFriends; ++i)
		{
			if (i == keepFriend || nextAngle >= angles.size())
			{
				continue;
			}
			const float centre = angles[nextAngle++];
			const XMFLOAT2* const place = nextPlace < formation.size() ? &formation[nextPlace] : nullptr;
			if (place != nullptr)
			{
				m_Friends[(size_t)i].InLine = lines[nextPlace++];
			}

			// A place in his direction, between the pass distances, at least MinBotSpacing from every
			// team-mate placed so far. A few tries; if none is clear (too many team-mates for the room),
			// the try that is furthest from the others.
			XMFLOAT2 best = player;
			float bestClearance = -1.f;
			for (int attempt = 0; attempt < 24; ++attempt)
			{
				const float angle = centre + RandomRange(-jitter, jitter);
				const float distance = RandomRange(MinPassDistance, std::max(MaxPassDistance, MinPassDistance + 1.f));
				const XMFLOAT2 direction = Direction(baseYaw + angle);
				XMFLOAT2 home = { player.x + direction.x * distance, player.y + direction.y * distance };
				if (place != nullptr)
				{
					home = { player.x + place->x + RandomRange(-FormationJitter, FormationJitter), player.y + place->y + RandomRange(-FormationJitter, FormationJitter) };
				}
				if (UsesFormation())
				{
					home.x = std::clamp(home.x, -pitchHalf.x, pitchHalf.x);
					home.y = std::clamp(home.y, -pitchHalf.y, pitchHalf.y);
				}
				if (zone != nullptr)
				{
					// Never in or right next to the zone: push the place forward along the run.
					const float gap = zone->GetGap(home);
					if (gap < EndlessMinZoneGap)
					{
						home.x += m_RunDirection.x * (EndlessMinZoneGap - gap);
						home.y += m_RunDirection.y * (EndlessMinZoneGap - gap);
					}
					// ... and never in the stands.
					ClampIntoCorridor(home, 300.f);
				}
				float clearance = 1.0e9f;
				for (const XMFLOAT2& other : placed)
				{
					clearance = std::min(clearance, Distance2D(home, other));
				}
				if (clearance > bestClearance)
				{
					bestClearance = clearance;
					best = home;
				}
				if (clearance >= MinBotSpacing)
				{
					break;
				}
			}

			BotSlot& slot = m_Friends[(size_t)i];
			slot.Home = best;
			placed.push_back(best);
			if (BotComponent* bot = GetBot(slot))
			{
				bot->PlaceAt(slot.Home, ballGround);
			}
		}

		// Opponents: each marks a different team-mate, picked at random. On the early levels there is one
		// opponent fewer than team-mates, so somebody is free. Later everyone is marked, one of them loosely.
		const int wantedEnemies = (m_Endless ? EndlessNumOpponents : NumOpponents) + (IsEveryoneMarkedLevel() ? 1 : 0);
		const int numActiveEnemies = std::clamp(wantedEnemies, 0, std::min((int)m_Enemies.size(), numFriends));

		std::vector<int> friendOrder;
		for (int i = 0; i < numFriends; ++i)
		{
			friendOrder.push_back(i);
		}
		for (int i = (int)friendOrder.size() - 1; i > 0; --i)
		{
			std::swap(friendOrder[(size_t)i], friendOrder[(size_t)RandomInt(0, i)]);
		}

		// Team-mates with their arms crossed are always marked (that is why they have given up), ahead of
		// the others in the order; the team-mate with the ball comes first of all, marked tightly.
		std::stable_partition(friendOrder.begin(), friendOrder.end(), [this](int index)
			{ return (football::FriendType)m_Friends[(size_t)index].Type == football::FriendType::ArmsCrossed; });
		if (keepFriend >= 0 && keepFriend < numFriends)
		{
			const auto found = std::find(friendOrder.begin(), friendOrder.end(), keepFriend);
			std::rotate(friendOrder.begin(), found, found + 1);
		}
		m_LastPasserFriend = -1;

		const bool oneLoose = IsEveryoneMarkedLevel() && numActiveEnemies > 0;
		int looseEnemy = oneLoose ? RandomInt(0, numActiveEnemies - 1) : -1;
		if (looseEnemy == 0 && keepFriend >= 0)
		{
			looseEnemy = numActiveEnemies > 1 ? RandomInt(1, numActiveEnemies - 1) : -1;
		}

		// Who marks whom: the active opponents take the first team-mates of the order, one each. A
		// team-mate with his arms crossed gets a thief (E1 side trap or E3 shadow) if one is free.
		using football::EnemyType;
		using football::FriendType;
		std::vector<int> markOf(m_Enemies.size(), -1);
		{
			std::vector<int> active;
			for (int i = 0; i < (int)m_Enemies.size(); ++i)
			{
				if (i < numActiveEnemies || i == keepEnemy)
				{
					active.push_back(i);
				}
			}
			const size_t marked = std::min(active.size(), friendOrder.size());
			std::vector<bool> taken(m_Enemies.size(), false);
			auto isThief = [this](int enemy)
			{
				const EnemyType type = (EnemyType)m_Enemies[(size_t)enemy].Type;
				return type == EnemyType::SideTrap || type == EnemyType::Shadow;
			};
			for (size_t k = 0; k < marked; ++k)
			{
				const int friendIndex = friendOrder[k];
				const bool crossed = (FriendType)m_Friends[(size_t)friendIndex].Type == FriendType::ArmsCrossed;
				int pick = -1;
				for (const int enemy : active)
				{
					if (!taken[(size_t)enemy] && (!crossed || isThief(enemy)))
					{
						pick = enemy;
						break;
					}
				}
				if (pick < 0)
				{
					for (const int enemy : active)
					{
						if (!taken[(size_t)enemy])
						{
							pick = enemy;
							break;
						}
					}
				}
				taken[(size_t)pick] = true;
				markOf[(size_t)pick] = friendIndex;
			}
		}

		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			BotSlot& enemy = m_Enemies[(size_t)i];
			const bool active = i < numActiveEnemies || i == keepEnemy;
			SetBotActive(enemy, active);
			if (!active || markOf[(size_t)i] < 0)
			{
				enemy.MarkedFriend = -1;
				continue;
			}

			const EnemyType type = (EnemyType)enemy.Type;
			const bool loose = i == looseEnemy && (type == EnemyType::Plain || type == EnemyType::LaneBlocker);
			enemy.MarkedFriend = markOf[(size_t)i];
			if (UsesFormation())
			{
				// A forward is marked by a defender, and the other way round.
				enemy.InLine = (football::Line)(football::kLineCount - 1 - (int)m_Friends[(size_t)enemy.MarkedFriend].InLine);
			}
			enemy.MarkDistance = loose ? LooseMarkDistance : TightMarkDistance;
			enemy.MarkSide = loose ? RandomRange(-250.f, 250.f) : RandomRange(-45.f, 45.f);

			// Where each character stands (the trees move them from here; see FootballAi.h).
			const bool onCrossed = (FriendType)m_Friends[(size_t)enemy.MarkedFriend].Type == FriendType::ArmsCrossed;
			const float sideSign = RandomInt(0, 1) == 1 ? 1.f : -1.f;
			switch (type)
			{
			case EnemyType::SideTrap:
				// Beside his man, the lane left open: the gap tempts the pass he is waiting for. On a
				// team-mate with his arms crossed he is close enough to step across and take it.
				enemy.MarkDistance = onCrossed ? 120.f : 60.f;
				enemy.MarkSide = sideSign * (EnemyReach + (onCrossed ? 30.f : RandomRange(80.f, 140.f)));
				break;
			case EnemyType::LaneBlocker:
				enemy.MarkSide = loose ? enemy.MarkSide : RandomRange(-20.f, 20.f);
				if (GetAi().LaneBlockerDistance > 0.f)
				{
					// Set by hand (AI Manager > Characters > E2): never the loose one.
					enemy.MarkDistance = GetAi().LaneBlockerDistance;
					enemy.MarkSide = RandomRange(-20.f, 20.f);
				}
				break;
			case EnemyType::Shadow:
				// Behind his man, out of the lane (and nearly out of sight behind him).
				enemy.MarkDistance = onCrossed ? -100.f : -RandomRange(120.f, 180.f);
				enemy.MarkSide = RandomRange(-40.f, 40.f);
				break;
			default:
				break;
			}

			// Whoever marks the team-mate with the ball stands off to one side, so the pass back has a clear path.
			enemy.MarksPassBack = enemy.MarkedFriend == keepFriend;
			if (enemy.MarkedFriend == keepFriend)
			{
				enemy.MarkDistance = TightMarkDistance;
				enemy.MarkSide = (RandomInt(0, 1) == 1 ? 1.f : -1.f) * (EnemyReach + 90.f);
			}

			// Stand on the passing lane, between the player and the team-mate.
			const XMFLOAT2 friendHome = m_Friends[(size_t)enemy.MarkedFriend].Home;
			const float length = std::max(Distance2D(player, friendHome), 0.001f);
			const XMFLOAT2 toPlayer = { (player.x - friendHome.x) / length, (player.y - friendHome.y) / length };
			const XMFLOAT2 side = { -toPlayer.y, toPlayer.x };
			enemy.Home = { friendHome.x + toPlayer.x * enemy.MarkDistance + side.x * enemy.MarkSide,
				friendHome.y + toPlayer.y * enemy.MarkDistance + side.y * enemy.MarkSide };
			if (m_Endless)
			{
				ClampIntoCorridor(enemy.Home, 200.f);
			}

			if (i != keepEnemy)
			{
				if (BotComponent* bot = GetBot(enemy))
				{
					bot->PlaceAt(enemy.Home, ballGround);
				}
			}
		}

		// A new picture: everybody has to look again (and the opponents start from their new places).
		ResetAgents();
	}

	// ---------------------------------------------------------------------------------------------
	// Bots: AFootballDrillManager::UpdateBots
	// ---------------------------------------------------------------------------------------------

	std::vector<float> GameManagerComponent::MakeLayoutAngles(int count, bool zones, float spreadHalfAngle, float& jitterOut)
	{
		std::vector<float> angles;
		if (zones)
		{
			// Front left and right, middle left and right, back left and right. More team-mates than six
			// go round the zones again (spaced out by MinBotSpacing); fewer take six zones at random.
			const float rows[3] = { ZoneFrontAngle, ZoneMiddleAngle, ZoneBackAngle };
			std::vector<float> six;
			for (const float row : rows)
			{
				six.push_back(-row);
				six.push_back(row);
			}
			while ((int)angles.size() < count)
			{
				for (int i = (int)six.size() - 1; i > 0; --i)
				{
					std::swap(six[(size_t)i], six[(size_t)RandomInt(0, i)]);
				}
				for (const float angle : six)
				{
					if ((int)angles.size() < count)
					{
						angles.push_back(angle);
					}
				}
			}
			jitterOut = ZoneHalfWidth;
			return angles;
		}

		// The fan: even directions. At 180 degrees they ring the player, so the spacing wraps all the way
		// round instead of doubling up at the two ends.
		const bool fullCircle = spreadHalfAngle >= 175.f;
		for (int i = 0; i < count; ++i)
		{
			if (fullCircle)
			{
				angles.push_back(360.f * (float)i / (float)count);
			}
			else
			{
				const float fraction = count > 1 ? (float)i / (float)(count - 1) : 0.5f;
				angles.push_back(-spreadHalfAngle + 2.f * spreadHalfAngle * fraction);
			}
		}
		const float spacing = fullCircle ? 360.f / (float)std::max(count, 1) : 2.f * spreadHalfAngle / (float)std::max(count - 1, 1);
		jitterOut = 0.2f * spacing;
		// Handed out at random so the same team-mate is not always on the same side.
		for (int i = (int)angles.size() - 1; i > 0; --i)
		{
			std::swap(angles[(size_t)i], angles[(size_t)RandomInt(0, i)]);
		}
		return angles;
	}

	void GameManagerComponent::RollBotTypes()
	{
		using football::EnemyType;
		using football::FriendType;
		// Each from the characters set to spawn (AI Manager > Characters); none set, or characters off:
		// plain.
		const AiManagerComponent& ai = GetAi();
		const bool botTypes = ai.BotTypes;
		std::vector<uint8_t> friendTypes;
		std::vector<uint8_t> enemyTypes;
		for (int type = 0; type < football::kFriendTypeCount; ++type)
		{
			if (ai.Friends[type].Spawn)
			{
				friendTypes.push_back((uint8_t)type);
			}
		}
		for (int type = 0; type < football::kRolledEnemyTypeCount; ++type)
		{
			if (ai.Enemies[type].Spawn)
			{
				enemyTypes.push_back((uint8_t)type);
			}
		}
		for (BotSlot& slot : m_Friends)
		{
			slot.Type = botTypes && !friendTypes.empty() ? friendTypes[(size_t)RandomInt(0, (int)friendTypes.size() - 1)] : 0;
		}
		for (BotSlot& slot : m_Enemies)
		{
			slot.Type = botTypes && !enemyTypes.empty() ? enemyTypes[(size_t)RandomInt(0, (int)enemyTypes.size() - 1)] : 0;
		}
		// A team-mate with his arms crossed is in a bad spot because somebody is set to steal it: there are
		// at least as many thieves (E1, E3, whichever spawn) as such team-mates, taken from the first
		// opponents (the ones every level puts on the pitch) by turning others into thieves.
		std::vector<uint8_t> thiefTypes;
		for (const EnemyType thief : { EnemyType::SideTrap, EnemyType::Shadow })
		{
			if (ai.Enemies[(int)thief].Spawn)
			{
				thiefTypes.push_back((uint8_t)thief);
			}
		}
		if (!botTypes || thiefTypes.empty())
		{
			return;
		}
		const auto isThief = [](const BotSlot& slot) { return (EnemyType)slot.Type == EnemyType::SideTrap || (EnemyType)slot.Type == EnemyType::Shadow; };
		const int crossed = (int)std::count_if(m_Friends.begin(), m_Friends.end(), [](const BotSlot& slot) { return slot.Active && (FriendType)slot.Type == FriendType::ArmsCrossed; });
		int thieves = (int)std::count_if(m_Enemies.begin(), m_Enemies.end(), isThief);
		for (BotSlot& slot : m_Enemies)
		{
			if (thieves >= crossed)
			{
				break;
			}
			if (!isThief(slot))
			{
				slot.Type = thiefTypes[(size_t)RandomInt(0, (int)thiefTypes.size() - 1)];
				++thieves;
			}
		}
	}

	void GameManagerComponent::RollPlayers()
	{
		// From a copy of the generator: the layouts of a seed stay what they were.
		std::mt19937 random = m_Random;
		random.discard(1000);
		std::uniform_real_distribution<float> rank(0.f, 1.f);
		const auto roll = [&](BotSlot& slot)
		{
			slot.SpeedRank = rank(random);
			slot.ReactionRank = rank(random);
			slot.InLine = (football::Line)std::min((int)(rank(random) * (float)football::kLineCount), football::kLineCount - 1);	// until a formation says
			slot.HasSpeed = rank(random) < 0.5f;
		};
		std::for_each(m_Friends.begin(), m_Friends.end(), roll);
		std::for_each(m_Enemies.begin(), m_Enemies.end(), roll);
		roll(m_Chaser);
	}

	bool GameManagerComponent::HasLeagueNumber(const BotSlot& slot, bool speed) const
	{
		const football::LeagueSettings& league = GetAi().League;
		if ((m_Endless ? 5 : GetLevel() + 1) < league.FromLevel || !(speed ? league.TopSpeed : league.ReactionTime))
		{
			return false;
		}
		const bool either = league.OnePerBot && league.TopSpeed && league.ReactionTime;
		return !either || slot.HasSpeed == speed;
	}

	bool GameManagerComponent::HasOwnReactionTime(const BotSlot& slot, bool opponent, int type) const
	{
		return !(opponent && (football::EnemyType)type == football::EnemyType::Presser) && HasLeagueNumber(slot, false);
	}

	float GameManagerComponent::GetTopSpeed(const BotSlot& slot) const
	{
		return HasLeagueNumber(slot, true) ? football::league::GetTopSpeed(slot.InLine, slot.SpeedRank, GetAi().League.Spread) : 0.f;
	}

	float GameManagerComponent::GetReactionTime(const BotSlot& slot, bool opponent, int type) const
	{
		const AiManagerComponent& ai = GetAi();
		const float base = HasOwnReactionTime(slot, opponent, type) ? football::league::GetReactionTime(slot.ReactionRank, ai.League.Spread)
			: opponent ? ai.GetProfile(GetLevel()).ReactionTime : 0.15f;
		const float late = opponent ? m_Upgrades.GetAmount(football::Upgrade::EnemyReaction, Upgrades) : 0.f;
		return football::GetReactionTime(ai.GetCharacter(opponent, type), base) + late;
	}

	std::vector<GameManagerComponent::PlayerNumbers> GameManagerComponent::GetPlayerNumbers(bool opponents) const
	{
		std::vector<PlayerNumbers> numbers;
		const std::vector<BotSlot>& slots = opponents ? m_Enemies : m_Friends;
		for (size_t i = 0; i < slots.size(); ++i)
		{
			const BotSlot& slot = slots[i];
			const BotComponent* bot = GetBot(slot);
			if (bot != nullptr && slot.Active)
			{
				const int type = opponents ? GetTypeNow(i) : slot.Type;
				numbers.push_back({ bot->GetOwner()->GetName(), slot.InLine, GetTopSpeed(slot), GetReactionTime(slot, opponents, type), HasOwnReactionTime(slot, opponents, type) });
			}
		}
		return numbers;
	}

	void GameManagerComponent::RefreshAgentTrees()
	{
		// A tree was applied in the behaviour tree editor (or reverted): every bot starts over on the
		// tree now in use for its role, as after a new layout.
		const uint32_t version = ai::TreeLibrary::Get().GetVersion();
		if (version == m_TreeVersion)
		{
			return;
		}
		ResetAgents();
		if (m_Chaser.Active)
		{
			if (BotComponent* bot = GetBot(m_Chaser))
			{
				football::ResetAgent(bot->GetAgent(), football::GetChaserTree(), (int)m_Enemies.size(), (uint32_t)m_Random(), m_Time);
			}
		}
		LogMessage("Behaviour trees changed: every bot starts over on the trees in use");
	}

	void GameManagerComponent::ResetAgents()
	{
		m_TreeVersion = ai::TreeLibrary::Get().GetVersion();
		// The senses' history goes too: a reaction time from now, the delayed picture would otherwise
		// still show everybody where they stood before the new layout.
		m_Senses.Clear();
		m_SneakingEnemy = -1;
		// The team rules start again too (their counts go on).
		const football::TeamRulesStats teamStats = m_TeamRules.Stats;
		m_TeamRules = football::TeamRulesState();
		m_TeamRules.Stats = teamStats;
		for (BotSlot& slot : m_Enemies)
		{
			slot.CoverFriend = -1;
			slot.CoverOther = -1;
			slot.Fooled = false;
			slot.StandDown = false;
			slot.Hold = false;
			slot.HeardFriend = -1;
			slot.HeardTime = -1.0e9;
		}
		for (BotSlot& slot : m_Friends)
		{
			slot.ListenRunning = false;
			slot.ListenTellAt = -1.0;
			slot.ListenToldAt = -1.0e9;
			slot.CrossWith = -1;
			slot.CrossReadyAt = 0.0;
		}
		// Each agent its own random sequence, from the drill's.
		const uint32_t seed = (uint32_t)m_Random();
		for (int i = 0; i < (int)m_Friends.size(); ++i)
		{
			if (BotComponent* bot = GetBot(m_Friends[(size_t)i]))
			{
				football::ResetAgent(bot->GetAgent(), football::GetTeammateTree(), i, seed + 101u * (uint32_t)i, m_Time);
				bot->GetAgent().DebugName = bot->GetOwner()->GetName() + " [" + football::ToString((football::FriendType)m_Friends[(size_t)i].Type) + "]";
			}
		}
		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			if (BotComponent* bot = GetBot(m_Enemies[(size_t)i]))
			{
				football::ResetAgent(bot->GetAgent(), i == m_Presser ? football::GetPresserTree() : football::GetOpponentTree(), i, seed + 7919u * (uint32_t)(i + 1), m_Time);
				bot->GetAgent().DebugName = bot->GetOwner()->GetName() + " [" + football::ToString((football::EnemyType)GetTypeNow((size_t)i)) + "]";
			}
		}
	}

	bool GameManagerComponent::IsAwareOfBall(const BotSlot& enemy) const
	{
		// It must have seen this pass: the ball moving, in the last moment. Having seen it lying at the
		// passer's feet before glancing away does not count.
		const BotComponent* bot = GetBot(enemy);
		const ai::KnownStimulus* ball = bot != nullptr ? bot->GetAiAgent()->Senses.Find(Ball) : nullptr;
		if (ball != nullptr && m_Time - ball->LastSeenTime < 0.4 && std::hypot(ball->Velocity.x, ball->Velocity.y) > 100.f)
		{
			return true;
		}
		// Or it reacted to this pass without seeing it (close to its path, ReactUnseenWithin).
		if (bot == nullptr || m_State != State::BallInPlay)
		{
			return false;
		}
		const float kickTime = (float)(m_Time - (double)m_StateTime);
		return bot->GetAiAgent()->Board.Get<float>(football::keys::HeardPassAt, -1000.f) >= kickTime - 0.05f;
	}

	bool GameManagerComponent::AreTeamRulesOn() const
	{
		return m_Endless || GetLevel() + 1 >= GetAi().TeamRules.FromLevel;
	}

	void GameManagerComponent::UpdateEnemyTeamRules()
	{
		using namespace football;
		const AiManagerComponent& ai = GetAi();
		if (!AreTeamRulesOn() && m_Presser < 0)
		{
			m_TeamRules.Attacker = -1;
			for (BotSlot& slot : m_Enemies)
			{
				slot.CoverFriend = -1;
				slot.CoverOther = -1;
				slot.StandDown = false;
				slot.Hold = false;
			}
			return;
		}
		TeamRulesInput input;
		input.Settings = &ai.TeamRules;
		input.On = AreTeamRulesOn();
		input.Presser = m_Presser;
		input.Press = &ai.Presser;
		input.PressMen = m_PressMen;
		input.PlayerHasBall = m_State == State::PlayerHasBall;
		input.Returning = m_State == State::Returning;
		input.Moving = IsMovingLevel() || m_Endless;
		input.Time = m_Time;
		input.Player = GetPlayerGround();
		if (const PlayerComponent* player = GetPlayer())
		{
			const float view = player->GetYaw() + player->GetScanYaw();
			input.PlayerLook = { std::cos(view), std::sin(view) };
		}
		for (const BotSlot& slot : m_Friends)
		{
			input.Friends.push_back(GetGroundOf(slot));
			input.FriendActive.push_back(slot.Active && GetBot(slot) != nullptr);
			input.FriendCrossWith.push_back(slot.CrossWith);
		}
		// The opponents (not the ENDLESS chaser: a role of his own). Last frame's attacks, as the
		// sneak and tackle updates saw them.
		std::vector<TeamMember> members(m_Enemies.size());
		for (size_t i = 0; i < m_Enemies.size(); ++i)
		{
			const BotSlot& slot = m_Enemies[i];
			TeamMember& member = members[i];
			member.Active = slot.Active && GetBot(slot) != nullptr;
			member.Position = GetGroundOf(slot);
			member.MarkedFriend = slot.MarkedFriend;
			const TacklePhase tackle = (TacklePhase)slot.TacklePhase;
			member.Attacking = member.Active && ((int)i == m_Presser || slot.SneakPhase != 0 || tackle == TacklePhase::WindUp || tackle == TacklePhase::Lunge || tackle == TacklePhase::Steal);
			// Keeps his man: a thief set on a team-mate with his arms crossed (that is his whole job).
			const EnemyType type = (EnemyType)slot.Type;
			member.Fixed = slot.MarkedFriend >= 0 && slot.MarkedFriend < (int)m_Friends.size()
				&& (FriendType)m_Friends[(size_t)slot.MarkedFriend].Type == FriendType::ArmsCrossed
				&& (type == EnemyType::SideTrap || type == EnemyType::Shadow);
		}
		ApplyEnemyTeamRules(input, members, m_TeamRules);
		for (size_t i = 0; i < m_Enemies.size(); ++i)
		{
			BotSlot& slot = m_Enemies[i];
			if (slot.MarksPassBack && members[i].MarkedFriend != slot.MarkedFriend)
			{
				// He stood aside for the pass back. With another man he has no pass to let through.
				slot.MarksPassBack = false;
				slot.MarkSide = 0.f;
			}
			slot.MarkedFriend = members[i].MarkedFriend;
			slot.CoverFriend = members[i].CoverFriend;
			slot.CoverSpot = members[i].CoverSpot;
			slot.CoverOther = members[i].CoverOther;
			slot.CoverCrowd = members[i].CoverCrowd;
			slot.CoverOtherCrowd = members[i].CoverOtherCrowd;
			slot.Hold = members[i].Hold;
			slot.HoldSpot = members[i].HoldSpot;
			slot.StandDown = members[i].StandDown;
		}
	}

	void GameManagerComponent::UpdateListening()
	{
		using namespace football;
		const ListenSettings& listen = GetAi().Listen;
		std::uniform_real_distribution<float> unit(0.f, 1.f);
		for (size_t i = 0; i < m_Friends.size(); ++i)
		{
			BotSlot& slot = m_Friends[i];
			const BotComponent* bot = GetBot(slot);
			if (!listen.Enabled || !slot.Active || bot == nullptr)
			{
				slot.ListenRunning = false;
				slot.ListenTellAt = -1.0;
				continue;
			}
			// A change of run: he starts running, stops, or turns sharply while running.
			const XMFLOAT2 velocity = bot->GetVelocity();
			const float speed = std::hypot(velocity.x, velocity.y);
			const bool running = speed > listen.RunSpeed;
			bool changed = running != slot.ListenRunning;
			if (running && !changed)
			{
				const float along = (velocity.x * slot.ListenDirection.x + velocity.y * slot.ListenDirection.y) / speed;
				changed = along < std::cos(XMConvertToRadians(listen.TurnAngle));
			}
			if (changed)
			{
				slot.ListenRunning = running;
				slot.ListenDirection = running ? XMFLOAT2{ velocity.x / speed, velocity.y / speed } : XMFLOAT2{ 0.f, 0.f };
				slot.ListenTellAt = m_Time + listen.Delay;	// a newer change puts the telling off again
			}
			else if (running && slot.ListenTellAt < 0.0 && listen.RepeatEvery > 0.f && (double)m_Time >= slot.ListenToldAt + (double)listen.RepeatEvery)
			{
				slot.ListenTellAt = m_Time;	// still on the same run: told again where he has got to
			}
			if (slot.ListenTellAt < 0.0 || (double)m_Time < slot.ListenTellAt)
			{
				continue;
			}
			slot.ListenTellAt = -1.0;
			slot.ListenToldAt = m_Time;
			// The opponent marking him (the nearest, if several) hears where he is and which way he goes, roughly.
			const XMFLOAT2 at = GetGroundOf(slot);
			BotSlot* marker = nullptr;
			float nearest = 1.0e30f;
			for (BotSlot& enemy : m_Enemies)
			{
				if (!enemy.Active || GetBot(enemy) == nullptr || enemy.MarkedFriend != (int)i)
				{
					continue;
				}
				const XMFLOAT2 where = GetGroundOf(enemy);
				const float distance = std::hypot(where.x - at.x, where.y - at.y);
				if (distance < nearest)
				{
					nearest = distance;
					marker = &enemy;
				}
			}
			if (marker == nullptr)
			{
				continue;
			}
			const float turn = XMConvertToRadians(listen.AngleError) * (unit(m_TeamPlayRandom) * 2.f - 1.f);
			const float off = listen.PositionError * std::sqrt(unit(m_TeamPlayRandom));
			const float offAngle = XM_2PI * unit(m_TeamPlayRandom);
			marker->HeardFriend = (int)i;
			marker->HeardTime = m_Time;
			marker->HeardPosition = { at.x + off * std::cos(offAngle), at.y + off * std::sin(offAngle) };
			marker->HeardVelocity = running
				? XMFLOAT2{ velocity.x * std::cos(turn) - velocity.y * std::sin(turn), velocity.x * std::sin(turn) + velocity.y * std::cos(turn) }
				: XMFLOAT2{ 0.f, 0.f };
			++m_ListenTells;
		}
	}

	void GameManagerComponent::UpdateCrossRuns()
	{
		using namespace football;
		const CrossSettings& cross = GetAi().Cross;
		const bool allowed = cross.Enabled && m_State == State::PlayerHasBall && (IsMovingLevel() || m_Endless);
		// A run lasts RunTime (or until crossing is no longer on); Cooldown after it, he may cross again.
		for (BotSlot& slot : m_Friends)
		{
			if (slot.CrossWith >= 0 && (!allowed || !slot.Active || GetBot(slot) == nullptr || (double)m_Time - slot.CrossStart >= (double)cross.RunTime))
			{
				slot.CrossWith = -1;
				slot.CrossReadyAt = m_Time + cross.Cooldown;
			}
		}
		if (!allowed || (double)m_Time < m_CrossNextCheck)
		{
			return;
		}
		m_CrossNextCheck = m_Time + std::max(cross.CheckEvery, 0.05f);
		auto canCross = [&](int index)
		{
			const BotSlot& slot = m_Friends[(size_t)index];
			const FriendType type = (FriendType)slot.Type;
			return slot.Active && GetBot(slot) != nullptr && slot.CrossWith < 0 && (double)m_Time >= slot.CrossReadyAt
				&& index != m_HolderFriend && (type == FriendType::Plain || type == FriendType::Shield || type == FriendType::Darts);
		};
		std::uniform_real_distribution<float> chance(0.f, 1.f);
		for (int i = 0; i < (int)m_Friends.size(); ++i)
		{
			for (int j = i + 1; j < (int)m_Friends.size() && canCross(i); ++j)
			{
				if (!canCross(j))
				{
					continue;
				}
				BotSlot& a = m_Friends[(size_t)i];
				BotSlot& b = m_Friends[(size_t)j];
				const XMFLOAT2 pa = GetGroundOf(a);
				const XMFLOAT2 pb = GetGroundOf(b);
				const float distance = std::hypot(pb.x - pa.x, pb.y - pa.y);
				if (distance > cross.Within || distance < 100.f || chance(m_TeamPlayRandom) >= cross.Chance)
				{
					continue;
				}
				// Each sets off towards the other, aimed PassApart to the right of him so they pass shoulder to
				// shoulder (straight at each other they met head-on and pushed), and keeps going that way
				// for RunTime. They take each other's area.
				const XMFLOAT2 along = { (pb.x - pa.x) / distance, (pb.y - pa.y) / distance };
				const XMFLOAT2 right = { along.y, -along.x };	// a's right; b's is the other way
				const float offset = std::min(cross.PassApart, distance * 0.5f);
				auto unit = [](float x, float y) { const float l = std::max(std::hypot(x, y), 0.001f); return XMFLOAT2{ x / l, y / l }; };
				a.CrossWith = j;
				b.CrossWith = i;
				a.CrossDirection = unit(pb.x + right.x * offset - pa.x, pb.y + right.y * offset - pa.y);
				b.CrossDirection = unit(pa.x - right.x * offset - pb.x, pa.y - right.y * offset - pb.y);
				a.CrossStart = b.CrossStart = m_Time;
				std::swap(a.Home, b.Home);
				++m_CrossRuns;
			}
		}
	}

	// ---------------------------------------------------------------------------------------------
	// AI director: the player's record
	// ---------------------------------------------------------------------------------------------

	bool GameManagerComponent::IsDirected() const
	{
		if (m_Endless)
		{
			return true;
		}
		const football::EndlessDirectorSettings& director = GetAi().Director;
		return (m_FreePlay ? director.InFreePlay : director.InStartGame) && GetLevel() + 1 >= director.FromLevel;
	}

	void GameManagerComponent::OpenRound()
	{
		// Forward: the way the run goes; outside ENDLESS the way he faces as the ball comes.
		const PlayerComponent* player = GetPlayer();
		m_RoundForward = m_Endless || player == nullptr ? m_RunDirection : XMFLOAT2{ std::cos(player->GetYaw()), std::sin(player->GetYaw()) };
		m_Round = football::RoundRecord();
		m_Round.DecisionAllowed = m_DecisionTimeTotal;
		m_RoundOpen = true;
		m_RoundStart = m_Time;
		m_RoundViewBins = 0;
		m_RoundViews.clear();
	}

	void GameManagerComponent::TrackRound(float deltaSeconds)
	{
		const PlayerComponent* player = GetPlayer();
		if (!m_RoundOpen || m_Round.Kicked || m_State != State::PlayerHasBall || player == nullptr)
		{
			return;
		}
		const float view = player->GetYaw() + player->GetScanYaw();
		float around = std::fmod(view, XM_2PI);
		if (around < 0.f)
		{
			around += XM_2PI;
		}
		m_RoundViewBins |= 1ull << (uint64_t)std::clamp((int)(around / XM_2PI * 36.f), 0, 35);
		// Behind him: more than 120 degrees off forward.
		if (std::cos(view) * m_RoundForward.x + std::sin(view) * m_RoundForward.y < -0.5f)
		{
			m_Round.LookedBehind = true;
		}
		m_RoundViews.push_back({ deltaSeconds, view });
	}

	void GameManagerComponent::RecordKick(float powerScale)
	{
		const PlayerComponent* player = GetPlayer();
		if (player == nullptr)
		{
			return;
		}
		if (!m_RoundOpen)
		{
			// A first-time pass, before the ball was his: a level of its own, with no decision to speak of.
			if (AiManagerComponent* ai = FindAiManager())
			{
				m_Director.OnLevelStart(*ai, *this);
			}
			OpenRound();
		}
		m_Round.Kicked = true;
		m_Round.DecisionTime = m_Time - m_RoundStart;
		m_Round.Power = std::clamp((powerScale - 1.f) / std::max(player->MaxPowerScale - 1.f, 0.001f), 0.f, 1.f);
		int sectors = 0;
		for (int i = 0; i < 36; ++i)
		{
			sectors += (m_RoundViewBins >> i) & 1ull ? 1 : 0;
		}
		m_Round.ScanCoverage = (float)sectors / 36.f;

		// Which team-mate it went to: the nearest in direction, within 25 degrees of the kick.
		const XMFLOAT2 at = GetPlayerGround();
		const XMFLOAT3 velocity = GetBallVelocity();
		XMFLOAT2 kick = { velocity.x, velocity.y };
		float length = std::hypot(kick.x, kick.y);
		if (length < 1.f)
		{
			const float view = player->GetYaw() + player->GetScanYaw();
			kick = { std::cos(view), std::sin(view) };
			length = 1.f;
		}
		kick = { kick.x / length, kick.y / length };
		int receiver = -1;
		float best = std::cos(XMConvertToRadians(25.f));
		for (int i = 0; i < (int)m_Friends.size(); ++i)
		{
			const BotSlot& slot = m_Friends[(size_t)i];
			if (!slot.Active || GetBot(slot) == nullptr)
			{
				continue;
			}
			const XMFLOAT2 where = GetGroundOf(slot);
			const float distance = std::hypot(where.x - at.x, where.y - at.y);
			const float along = distance > 1.f ? ((where.x - at.x) * kick.x + (where.y - at.y) * kick.y) / distance : -1.f;
			if (along > best)
			{
				best = along;
				receiver = i;
			}
		}
		const XMFLOAT2 attack = m_Endless ? m_RunDirection : XMFLOAT2{ 1.f, 0.f };	// his team attacks along +X (Formation.h)
		const float side = attack.x * kick.y - attack.y * kick.x;
		m_Round.Side = side > 0.17f ? 1 : (side < -0.17f ? -1 : 0);	// +Y is to the right of +X
		m_Round.Backward = attack.x * kick.x + attack.y * kick.y < 0.f;
		if (receiver < 0)
		{
			return;
		}
		const BotSlot& slot = m_Friends[(size_t)receiver];
		const XMFLOAT2 where = GetGroundOf(slot);
		m_Round.HasReceiver = true;
		m_Round.PassDistance = std::hypot(where.x - at.x, where.y - at.y);
		m_Round.ReceiverCrossing = slot.CrossWith >= 0;
		// How long his view was on the receiver while he held the ball.
		const float toReceiver = std::atan2(where.y - at.y, where.x - at.x);
		float total = 0.f;
		float on = 0.f;
		for (const XMFLOAT2& sample : m_RoundViews)
		{
			total += sample.x;
			on += std::fabs(WrapDegrees(XMConvertToDegrees(sample.y - toReceiver))) < 15.f ? sample.x : 0.f;
		}
		m_Round.LookAtReceiver = total > 0.f ? on / total : 0.f;
		// His marker (the nearest opponent marking him): looking at him, or not (none: free).
		const football::AiProfile& profile = GetAiProfile();
		bool watched = false;
		float nearest = 1.0e30f;
		for (const football::BotFacts& enemy : m_AiWorld.Enemies)
		{
			if (!enemy.Active || enemy.MarkedFriend != receiver)
			{
				continue;
			}
			const float distance = std::hypot(where.x - enemy.Position.x, where.y - enemy.Position.y);
			if (distance < nearest)
			{
				nearest = distance;
				const float toHim = XMConvertToDegrees(std::atan2(where.y - enemy.Position.y, where.x - enemy.Position.x));
				watched = distance <= profile.VisionRange && std::fabs(WrapDegrees(enemy.LookYaw - toHim)) <= profile.VisionHalfAngle;
			}
		}
		m_Round.ReceiverMarkerAway = !watched;
	}

	void GameManagerComponent::CloseRound(DrillMessage outcome)
	{
		m_RoundOpen = false;
		if (!m_Round.Kicked)
		{
			m_Round.DecisionTime = m_Time - m_RoundStart;
			int sectors = 0;
			for (int i = 0; i < 36; ++i)
			{
				sectors += (m_RoundViewBins >> i) & 1ull ? 1 : 0;
			}
			m_Round.ScanCoverage = (float)sectors / 36.f;
		}
		m_Round.Outcome = (uint8_t)outcome;
		if (AiManagerComponent* ai = FindAiManager())
		{
			m_Director.AddRound(m_Round, *ai, *this);
		}
	}

	void GameManagerComponent::BuildAiWorld()
	{
		using namespace football;
		World& world = m_AiWorld;
		const float speedScale = GetSpeedScale();
		const BallComponent* ball = GetBall();
		const PlayerComponent* player = GetPlayer();

		switch (m_State)
		{
		case State::PlayerHasBall: world.CurrentPhase = Phase::PlayerHasBall; break;
		case State::BallInPlay: world.CurrentPhase = Phase::BallInPlay; break;
		case State::BotHasBall: world.CurrentPhase = Phase::BotHasBall; break;
		case State::Returning: world.CurrentPhase = Phase::Returning; break;
		case State::GameOver: world.CurrentPhase = Phase::GameOver; break;
		default: world.CurrentPhase = Phase::Idle; break;
		}
		world.Time = m_Time;
		world.Moving = IsMovingLevel();
		world.Endless = m_Endless;
		world.BallId = Ball;
		world.PlayerId = m_Player;
		world.Ball = GetBallLocation();
		world.BallVelocity = GetBallVelocity();
		world.Player = GetPlayerGround();
		world.PlayerCharging = GetPlayer() != nullptr && GetPlayer()->IsCharging();
		world.PlayerChargingFor = GetPlayer() != nullptr ? GetPlayer()->GetChargingFor() : -1.f;
		world.Fake = m_Fake;
		world.HolderFriend = m_HolderFriend;
		world.HolderEnemy = m_HolderEnemy;
		world.LastPasserFriend = m_LastPasserFriend;
		world.FriendlySpeed = FriendlySpeed * speedScale * m_Upgrades.GetFactor(Upgrade::TeamSpeed, Upgrades);
		world.EnemySpeed = EnemySpeed * speedScale;
		world.EnemyPace = m_Upgrades.GetFactor(Upgrade::EnemySpeed, Upgrades);
		world.CloseDownSpeedScale = CloseDownSpeedScale;
		world.TightMarkDistance = TightMarkDistance;
		world.EnemyReach = EnemyReach;
		world.MinPassDistance = MinPassDistance;
		world.MaxPassDistance = MaxPassDistance;
		const AiManagerComponent& ai = GetAi();
		world.Profile = ai.GetProfile(GetLevel());
		world.Tackles = ai.Tackles;
		world.Sneak = ai.Sneak;
		world.Cuts = ai.Cuts;
		world.TeamRules = ai.TeamRules;
		world.Listen = ai.Listen;
		world.Cross = ai.Cross;
		world.TeamRulesOn = AreTeamRulesOn();
		world.AttackingEnemy = world.TeamRulesOn ? m_TeamRules.Attacker : -1;
		world.ArmsCrossed = ai.ArmsCrossed;
		world.Chaser = ai.Chaser;
		world.Presser = ai.Presser;
		world.PressingEnemy = m_Presser;
		world.FakePasses = ai.FakePasses;
		world.SneakingEnemy = m_SneakingEnemy;
		world.ForceSneakEnemy = m_ForceSneakEnemy;
		world.PhaseTime = m_StateTime;
		world.Level = GetLevel() + 1;
		world.LevelCount = std::max(NumLevels, 1);
		world.ForceTackleEnemy = m_ForceTackleEnemy;
		world.ForceFake = m_ForceFake;
		world.BallModel = ball;
		world.History = &m_Senses;
		const DeadZoneComponent* zone = m_Endless ? GetDeadZone() : nullptr;
		world.HasZone = zone != nullptr;
		if (zone != nullptr)
		{
			world.ZoneNormal = zone->GetDirection();
			world.ZonePlane = zone->GetPlaneDistance();
			world.MinZoneGap = EndlessMinZoneGap;
		}
		if (world.Endless) 
		{
			world.Level = 5;
		}
		XMFLOAT2 corridorSide = { 0.f, 1.f };
		float corridorCentre = 0.f;
		float corridorHalfWidth = 0.f;
		world.HasCorridor = GetEndlessCorridor(corridorSide, corridorCentre, corridorHalfWidth);
		world.CorridorSide = corridorSide;
		world.CorridorCentre = corridorCentre;
		world.CorridorHalfWidth = corridorHalfWidth - kBarrierThickness;
		if (UsesFormation())
		{
			// The far places are in passing range too, and nobody runs over the touchline into the stand.
			world.MaxPassDistance = std::max(MaxPassDistance, FormationMaxDistance);
			if (const PlayerComponent* bounds = GetPlayer())
			{
				world.HasCorridor = true;
				world.CorridorSide = { 0.f, 1.f };
				world.CorridorCentre = 0.f;
				world.CorridorHalfWidth = bounds->AreaHalfSize.y;
			}
		}

		// Both teams, and what everyone could see: the stimuli for the senses' history and the grid.
		std::vector<ai::Stimulus> stimuli;
		world.Grid.Clear();
		auto addTeam = [&](const std::vector<BotSlot>& slots, std::vector<BotFacts>& out, uint32_t kind, uint32_t tag)
		{
			out.resize(slots.size());
			for (size_t i = 0; i < slots.size(); ++i)
			{
				const BotSlot& slot = slots[i];
				BotFacts& facts = out[i];
				const BotComponent* bot = GetBot(slot);
				facts.Id = slot.Id;
				facts.Active = slot.Active && bot != nullptr;
				facts.Position = GetGroundOf(slot);
				facts.Home = slot.Home;
				facts.MarkedFriend = slot.MarkedFriend;
				facts.MarkDistance = slot.MarkDistance;
				// E2's distance set by hand applies at once (not only from the next layout).
				if (kind == kOpponent && (EnemyType)slot.Type == EnemyType::LaneBlocker && ai.LaneBlockerDistance > 0.f && !slot.MarksPassBack)
				{
					facts.MarkDistance = ai.LaneBlockerDistance;
				}
				facts.MarkSide = slot.MarkSide;
				facts.Type = slot.Type;
				facts.TopSpeed = GetTopSpeed(slot);
				facts.CoverFriend = slot.CoverFriend;
				facts.CoverSpot = slot.CoverSpot;
				facts.CoverOther = slot.CoverOther;
				facts.CoverCrowd = slot.CoverCrowd;
				facts.CoverOtherCrowd = slot.CoverOtherCrowd;
				facts.Hold = slot.Hold;
				facts.HoldSpot = slot.HoldSpot;
				facts.StandDown = slot.StandDown;
				facts.Ordered = bot != nullptr && bot->GetAiAgent()->Order.IsSet();
				facts.HeardFriend = slot.HeardFriend;
				facts.HeardTime = slot.HeardTime;
				facts.HeardPosition = slot.HeardPosition;
				facts.HeardVelocity = slot.HeardVelocity;
				facts.CrossWith = slot.CrossWith;
				facts.CrossDirection = slot.CrossDirection;
				if (!facts.Active)
				{
					continue;
				}
				facts.LookYaw = bot->GetLookYaw();
				const XMFLOAT2 velocity = bot->GetVelocity();
				facts.Velocity = velocity;
				ai::Stimulus stimulus;
				stimulus.Id = slot.Id;
				stimulus.Kind = kind;
				stimulus.Position = { facts.Position.x, facts.Position.y, 0.f };
				stimulus.Velocity = { velocity.x, velocity.y, 0.f };
				stimulus.Yaw = bot->GetLookYaw();
				stimuli.push_back(stimulus);
				world.Grid.Insert(slot.Id, tag, facts.Position);
			}
		};
		addTeam(m_Friends, world.Friends, kTeammate, kTagTeammate);
		// The opponents, and the ENDLESS chaser after them (in or out, so its index never changes).
		std::vector<BotSlot> enemies = m_Enemies;
		enemies.push_back(m_Chaser);
		addTeam(enemies, world.Enemies, kOpponent, kTagOpponent);
		if (m_Presser >= 0)
		{
			football::BotFacts& presser = world.Enemies[(size_t)m_Presser];
			presser.Type = GetTypeNow((size_t)m_Presser);
			presser.LeftFriend = m_PressLeft;
			presser.LeftCovered = IsPassCovered(m_PressLeft);
		}

		ai::Stimulus ballStimulus;
		ballStimulus.Id = Ball;
		ballStimulus.Kind = kBall;
		ballStimulus.Position = world.Ball;
		ballStimulus.Velocity = world.BallVelocity;
		stimuli.push_back(ballStimulus);
		if (player != nullptr)
		{
			// The passer's facing is part of what can be seen: where he looks, scan included.
			ai::Stimulus playerStimulus;
			playerStimulus.Id = m_Player;
			playerStimulus.Kind = kPlayer;
			playerStimulus.Position = { world.Player.x, world.Player.y, 0.f };
			playerStimulus.Velocity = player->GetVelocity();
			playerStimulus.Yaw = XMConvertToDegrees(player->GetYaw() + player->GetScanYaw());
			stimuli.push_back(playerStimulus);
		}
		m_Senses.Push(m_Time, stimuli);

		// Which team-mate is the pass heading for? The one closest to the ball's path goes to meet it.
		world.ReceiverFriend = -1;
		if (m_State == State::BallInPlay)
		{
			float bestDistance = 600.f;	// nobody reacts to a ball passing further away than this
			for (int i = 0; i < (int)world.Friends.size(); ++i)
			{
				const XMFLOAT2 location = world.Friends[(size_t)i].Position;
				const float distance = Distance2D(location, world.PointOnBallPath(location));
				if (world.Friends[(size_t)i].Active && distance < bestDistance)
				{
					bestDistance = distance;
					world.ReceiverFriend = i;
				}
			}
		}
	}

	void GameManagerComponent::ObeyOrder(BotComponent& bot) const
	{
		// The AI debugger's order in place of what the tree wants his legs to do (its target on the
		// blackboard too, so the debugger draws where he really goes).
		const ai::DebugOrder& order = bot.GetAgent().Order;
		ai::Blackboard& board = bot.GetAgent().Board;
		board.Erase(football::keys::LungeVelocity);
		board.Erase(football::keys::SlowFrom);
		board.Erase(football::keys::FaceWhileMoving);
		if (order.What == ai::DebugOrder::Kind::Stop)
		{
			board.Erase(football::keys::MoveTarget);
			board.Erase(football::keys::MoveSpeed);
			return;
		}
		// Runs on until he is told otherwise, or gets to the edge of the ground there is to run on.
		const XMFLOAT3& p = bot.GetOwner()->GetTransform().Position;
		XMFLOAT2 target = { p.x + order.Direction.x * 600.f, p.y + order.Direction.y * 600.f };
		const PlayerComponent* player = GetPlayer();
		if (m_Endless)
		{
			ClampIntoCorridor(target, 150.f);
		}
		else if (player != nullptr)
		{
			target.x = std::clamp(target.x, -player->AreaHalfSize.x, player->AreaHalfSize.x);
			target.y = std::clamp(target.y, -player->AreaHalfSize.y, player->AreaHalfSize.y);
		}
		board.Set(football::keys::MoveTarget, target);
		board.Set(football::keys::MoveSpeed, order.Speed);
	}

	void GameManagerComponent::UpdateBots(float deltaSeconds)
	{
		BuildAiWorld();
		const AiManagerComponent& ai = GetAi();
		const football::AiProfile& profile = ai.GetProfile(GetLevel());

		// Everyone who thinks this frame, with his character's settings.
		struct Thinker
		{
			BotComponent* Bot;
			bool Opponent;
			football::CharacterSettings Character;
			float ReactionTime;
			float TopSpeed;		// 0: not in use (LeagueSettings)
		};
		std::vector<Thinker> thinkers;
		for (const BotSlot& slot : m_Friends)
		{
			if (BotComponent* bot = GetBot(slot); bot != nullptr && slot.Active)
			{
				thinkers.push_back({ bot, false, ai.GetCharacter(false, slot.Type), GetReactionTime(slot, false, slot.Type), GetTopSpeed(slot) });
			}
		}
		for (size_t i = 0; i <= m_Enemies.size(); ++i)
		{
			const BotSlot& slot = i < m_Enemies.size() ? m_Enemies[i] : m_Chaser;
			BotComponent* bot = GetBot(slot);
			if (bot != nullptr && slot.Active)
			{
				const int type = i < m_Enemies.size() ? GetTypeNow(i) : slot.Type;
				thinkers.push_back({ bot, true, ai.GetCharacter(true, type), GetReactionTime(slot, true, type), GetTopSpeed(slot) });
			}
		}

		// ---- Think: each agent looks (its senses) and walks its tree ----
		// Every agent reads the same snapshot and writes only to itself, so they can all think at once,
		// and the result is the same as one after another (the tests check that).
		const football::World& world = m_AiWorld;
		const double now = m_Time;
		auto think = [&thinkers, &world, &profile, now, deltaSeconds](uint32_t begin, uint32_t end)
		{
			for (uint32_t i = begin; i < end; ++i)
			{
				BotComponent& bot = *thinkers[i].Bot;
				ai::Agent& agent = bot.GetAgent();
				ai::PerceptionSettings& senses = agent.Senses.Settings;
				senses.ReactionTime = thinkers[i].ReactionTime;
				if (thinkers[i].Opponent)
				{
					senses.VisionHalfAngle = profile.VisionHalfAngle;
					senses.NearSenseRadius = 80.f;	// inside its reach: a ball it has not seen can get past
					senses.PredictFor = profile.PredictManFor;	// how far ahead it guesses where its man has gone
				}
				else
				{
					// Team-mates are on your side: wide eyes, quick.
					senses.VisionHalfAngle = 110.f;
				}
				senses.VisionRange = profile.VisionRange;	// everyone sees as far (the level's setting)
				agent.Senses.Update(*world.History, now, bot.GetEyePosition(), bot.GetLookYaw(), bot.GetOwner()->GetId());
				agent.Think(&world, deltaSeconds, now);
				football::NoteForDebugger(agent, world, now, thinkers[i].Opponent);
			}
		};
		const auto thinkStart = std::chrono::steady_clock::now();
		JobSystem* jobs = JobSystem::Get();
		if (jobs != nullptr && GetAi().ThinkInParallel)
		{
			jobs->ParallelFor("AI think", (uint32_t)thinkers.size(), 2, think);
		}
		else
		{
			think(0, (uint32_t)thinkers.size());
		}
		m_ThinkMilliseconds = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - thinkStart).count();

		// ---- Act: hand each bot its decision (main thread: this moves objects) ----
		const XMFLOAT2 ballGround = Flat(world.Ball);
		for (const Thinker& thinker : thinkers)
		{
			BotComponent& bot = *thinker.Bot;
			ai::Blackboard& board = bot.GetAgent().Board;
			const ai::DebugOrder& order = bot.GetAgent().Order;
			if (order.IsSet())
			{
				ObeyOrder(bot);
			}
			// Opponents turn their heads at the level's speed; team-mates at the default.
			bot.SetHeadTurnRate(thinker.Opponent ? profile.HeadTurnRate : BotComponent::kHeadTurnRate);
			// The pose and a lunge are asked for on every think that wants them, so they are cleared once
			// handed over; the tackle phase is kept on the board while the tackle lasts.
			bot.SetHeldPose(board.Get<int>(football::keys::HeldPose, 0));
			board.Erase(football::keys::HeldPose);
			bot.SetTacklePhase(board.Get<int>(football::keys::TacklePhase, 0));
			if (board.Has(football::keys::LungeVelocity))
			{
				bot.Lunge(board.Get<XMFLOAT2>(football::keys::LungeVelocity));
				board.Erase(football::keys::LungeVelocity);
			}
			if (board.Has(football::keys::MoveTarget))
			{
				// Each character runs at its own share of what its tree asked for, round anyone in the way.
				const XMFLOAT2 wanted = board.Get<XMFLOAT2>(football::keys::MoveTarget);
				const XMFLOAT2 target = ai.SolidBots ? SteerAround(bot, wanted) : wanted;
				// Opponents (Marking on) brake in time to stop on their spot instead of running past it, and
				// markers start slowing down at least the level's "slow down from" out.
				float speed = board.Get<float>(football::keys::MoveSpeed) * (order.IsSet() ? 1.f : thinker.Character.SpeedScale);
				if (thinker.TopSpeed > 0.f && !order.IsSet())
				{
					// Faster or slower than the others by as much as his top speed is, and never above it.
					speed = std::min(speed * thinker.TopSpeed / football::league::kAverageTopSpeed, thinker.TopSpeed);
				}
				if (thinker.Opponent && !order.IsSet())
				{
					speed *= m_AiWorld.EnemyPace;
				}
				bot.MoveToward(target, speed, thinker.Opponent && ai.Marking.BrakeInTime, board.Get<float>(football::keys::SlowFrom, 0.f));
			}
			else
			{
				bot.StopMoving();
			}
			bot.SetFaceWhileMoving(board.Get<bool>(football::keys::FaceWhileMoving));
			bot.SetFaceTarget(board.Get<XMFLOAT2>(football::keys::FaceTarget, ballGround));
			bot.SetLookTarget(board.Get<XMFLOAT2>(football::keys::LookTarget, ballGround));
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Save / load
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::Save(Json& out, const SerializationContext& /*context*/) const
	{
		out["ball"] = Ball;
		out["friendlyBotTemplate"] = FriendlyBotTemplate;
		out["enemyBotTemplate"] = EnemyBotTemplate;
		out["deadZone"] = DeadZone;

		out["ballsPerLevel"] = BallsPerLevel;
		out["numLevels"] = NumLevels;
		out["numLives"] = NumLives;
		out["startLevel"] = StartLevel;
		out["endlessStartLevel"] = EndlessStartLevel;
		out["hideSceneBots"] = HideSceneBots;
		out["startInMenu"] = StartInMenu;
		out["startOnCentreSpot"] = StartOnCentreSpot;
		out["useFormation"] = UseFormation;
		out["playerPlace"] = PlayerPlace;
		out["formationJitter"] = FormationJitter;
		out["formationMaxDistance"] = FormationMaxDistance;
		out["recentreOnLayout"] = RecentreOnLayout;
		out["recentreBeyond"] = RecentreBeyond;
		out["decisionTimeStart"] = DecisionTimeStart;
		out["decisionTimeMid"] = DecisionTimeMid;
		out["decisionTimeMin"] = DecisionTimeMin;
		out["clockShrinkStartPass"] = ClockShrinkStartPass;
		out["clockMidPass"] = ClockMidPass;
		out["clockMinPass"] = ClockMinPass;
		out["numTeammates"] = NumTeammates;
		out["numOpponents"] = NumOpponents;
		out["endlessNumTeammates"] = EndlessNumTeammates;
		out["endlessNumOpponents"] = EndlessNumOpponents;
		out["minPassDistance"] = MinPassDistance;
		out["maxPassDistance"] = MaxPassDistance;
		out["spreadHalfAngle"] = SpreadHalfAngle;
		out["zoneLayout"] = ZoneLayout;
		out["zoneFrontAngle"] = ZoneFrontAngle;
		out["zoneMiddleAngle"] = ZoneMiddleAngle;
		out["zoneBackAngle"] = ZoneBackAngle;
		out["zoneHalfWidth"] = ZoneHalfWidth;
		out["minBotSpacing"] = MinBotSpacing;
		out["tightMarkDistance"] = TightMarkDistance;
		out["looseMarkDistance"] = LooseMarkDistance;
		out["friendlySpeed"] = FriendlySpeed;
		out["enemySpeed"] = EnemySpeed;
		out["speedGainPerLevel"] = SpeedGainPerLevel;
		out["maxSpeedScale"] = MaxSpeedScale;
		out["friendlyReach"] = FriendlyReach;
		out["friendlyReachStanding"] = FriendlyReachStanding;
		out["enemyReach"] = EnemyReach;
		out["holdTime"] = HoldTime;
		out["closeDownSpeedScale"] = CloseDownSpeedScale;
		out["returnPassSpeedByLevel"] = MakeVector(ReturnPassSpeedByLevel, 5);

		// The AI's settings are the AI Manager's to save.
		out["randomSeed"] = (int)RandomSeed;
		out["scanAngle"] = ScanAngle;
		out["scanSpeed"] = ScanSpeed;
		out["eyeHeight"] = EyeHeight;
		out["holdDistance"] = HoldDistance;
		Json upgrades = Json::object();
		Upgrades.Save(upgrades);
		out["upgrades"] = std::move(upgrades);
		out["dashSpeed"] = DashSpeed;
		out["dashTime"] = DashTime;
		out["dashInvulnerableTime"] = DashInvulnerableTime;
		out["playerBody"] = PlayerBody;
		out["playerKitColor"] = MakeVector(PlayerKitColor.x, PlayerKitColor.y, PlayerKitColor.z);
		out["playerBodyBack"] = PlayerBodyBack;
		out["endlessSpreadHalfAngle"] = EndlessSpreadHalfAngle;
		out["endlessZoneLayout"] = EndlessZoneLayout;
		out["endlessMinZoneGap"] = EndlessMinZoneGap;
		out["endlessStands"] = EndlessStands;
		out["standsAhead"] = StandsAhead;
		out["standsBehind"] = StandsBehind;
		out["freePlayLevel"] = FreePlayLevel;
		out["freePlayLives"] = FreePlayLives;
		out["freePlayTime"] = FreePlayTime;
		out["playerModel"] = PlayerModel;
		out["hairModel"] = HairModel;
		out["playerModelHeight"] = PlayerModelHeight;
		out["playerModelTurn"] = PlayerModelTurn;
		out["hairColor"] = MakeVector(HairColor.x, HairColor.y, HairColor.z);
	}

	void GameManagerComponent::Load(const Json& in, const SerializationContext& /*context*/)
	{
		ReadField(in, "ball", Ball);
		ReadField(in, "friendlyBotTemplate", FriendlyBotTemplate);
		ReadField(in, "enemyBotTemplate", EnemyBotTemplate);
		ReadField(in, "deadZone", DeadZone);

		ReadField(in, "ballsPerLevel", BallsPerLevel);
		ReadField(in, "numLevels", NumLevels);
		ReadField(in, "numLives", NumLives);
		ReadField(in, "startLevel", StartLevel);
		ReadField(in, "endlessStartLevel", EndlessStartLevel);
		ReadField(in, "hideSceneBots", HideSceneBots);
		ReadField(in, "startInMenu", StartInMenu);
		ReadField(in, "startOnCentreSpot", StartOnCentreSpot);
		ReadField(in, "useFormation", UseFormation);
		ReadField(in, "playerPlace", PlayerPlace);
		ReadField(in, "formationJitter", FormationJitter);
		ReadField(in, "formationMaxDistance", FormationMaxDistance);
		ReadField(in, "recentreOnLayout", RecentreOnLayout);
		ReadField(in, "recentreBeyond", RecentreBeyond);
		ReadField(in, "decisionTimeStart", DecisionTimeStart);
		ReadField(in, "decisionTimeMid", DecisionTimeMid);
		ReadField(in, "decisionTimeMin", DecisionTimeMin);
		ReadField(in, "clockShrinkStartPass", ClockShrinkStartPass);
		ReadField(in, "clockMidPass", ClockMidPass);
		ReadField(in, "clockMinPass", ClockMinPass);
		ReadField(in, "numTeammates", NumTeammates);
		ReadField(in, "numOpponents", NumOpponents);
		// Older files: ENDLESS played with the same numbers, so it still does until it is given its own.
		EndlessNumTeammates = NumTeammates;
		EndlessNumOpponents = NumOpponents;
		ReadField(in, "endlessNumTeammates", EndlessNumTeammates);
		ReadField(in, "endlessNumOpponents", EndlessNumOpponents);
		ReadField(in, "minPassDistance", MinPassDistance);
		ReadField(in, "maxPassDistance", MaxPassDistance);
		ReadField(in, "zoneLayout", ZoneLayout);
		ReadField(in, "zoneFrontAngle", ZoneFrontAngle);
		ReadField(in, "zoneMiddleAngle", ZoneMiddleAngle);
		ReadField(in, "zoneBackAngle", ZoneBackAngle);
		ReadField(in, "zoneHalfWidth", ZoneHalfWidth);
		ReadField(in, "minBotSpacing", MinBotSpacing);
		ReadField(in, "spreadHalfAngle", SpreadHalfAngle);
		ReadField(in, "tightMarkDistance", TightMarkDistance);
		ReadField(in, "looseMarkDistance", LooseMarkDistance);
		ReadField(in, "friendlySpeed", FriendlySpeed);
		ReadField(in, "enemySpeed", EnemySpeed);
		ReadField(in, "speedGainPerLevel", SpeedGainPerLevel);
		ReadField(in, "maxSpeedScale", MaxSpeedScale);
		ReadField(in, "friendlyReach", FriendlyReach);
		ReadField(in, "friendlyReachStanding", FriendlyReachStanding);
		ReadField(in, "enemyReach", EnemyReach);
		ReadField(in, "holdTime", HoldTime);
		ReadField(in, "closeDownSpeedScale", CloseDownSpeedScale);
		ReadVector(JsonGet(in, "returnPassSpeedByLevel"), ReturnPassSpeedByLevel, 5);

		// Saved before the AI Manager existed: the AI's settings were here. Kept for ScanPassGame to move
		// to a new AI Manager (UpgradeLoadedScene); AiManagerComponent::Load reads the same keys.
		m_LegacyAi.reset();
		if (in.contains("aiLevels") || in.contains("tackles") || in.contains("botTypes") || in.contains("thinkInParallel"))
		{
			m_LegacyAi = std::make_shared<const Json>(in);
		}
		int seed = (int)RandomSeed;
		ReadField(in, "randomSeed", seed);
		RandomSeed = (unsigned)std::max(seed, 0);
		ReadField(in, "scanAngle", ScanAngle);
		ReadField(in, "scanSpeed", ScanSpeed);
		ReadField(in, "eyeHeight", EyeHeight);
		ReadField(in, "holdDistance", HoldDistance);
		Upgrades.Load(JsonGet(in, "upgrades"));	// older files: none (the defaults: on)
		ReadField(in, "dashSpeed", DashSpeed);	// older files: none (1200 cm/s for a second)
		ReadField(in, "dashTime", DashTime);
		ReadField(in, "dashInvulnerableTime", DashInvulnerableTime);
		ReadField(in, "playerBody", PlayerBody);	// older files: none (on, black)
		ReadVector(JsonGet(in, "playerKitColor"), &PlayerKitColor.x, 3);
		ReadField(in, "playerBodyBack", PlayerBodyBack);
		ReadField(in, "endlessSpreadHalfAngle", EndlessSpreadHalfAngle);
		ReadField(in, "endlessZoneLayout", EndlessZoneLayout);
		ReadField(in, "endlessMinZoneGap", EndlessMinZoneGap);
		ReadField(in, "endlessStands", EndlessStands);
		ReadField(in, "standsAhead", StandsAhead);
		ReadField(in, "standsBehind", StandsBehind);
		ReadField(in, "freePlayLevel", FreePlayLevel);
		ReadField(in, "freePlayLives", FreePlayLives);
		ReadField(in, "freePlayTime", FreePlayTime);
		ReadField(in, "playerModel", PlayerModel);
		ReadField(in, "hairModel", HairModel);
		ReadField(in, "playerModelHeight", PlayerModelHeight);
		ReadField(in, "playerModelTurn", PlayerModelTurn);
		ReadVector(JsonGet(in, "hairColor"), &HairColor.x, 3);
		OnValidate();
	}
}
