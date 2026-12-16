#include "game/GameManager.h"

#include "game/SoundEvents.h"
#include "core/JobSystem.h"
#include "core/Input.h"
#include "core/Json.h"
#include "core/Log.h"
#include "game/BallComponent.h"
#include "game/BotComponent.h"
#include "game/DeadZoneComponent.h"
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
		NumTeammates = std::clamp(NumTeammates, 1, 11);
		NumOpponents = std::clamp(NumOpponents, 0, 11);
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
		Tackles.FromLevel = std::clamp(Tackles.FromLevel, 1, 5);
		Tackles.Chance = std::clamp(Tackles.Chance, 0.f, 1.f);
		Tackles.FakeChance = std::clamp(Tackles.FakeChance, 0.f, 1.f);
		Tackles.WindUp = std::max(Tackles.WindUp, 0.3f);
		Tackles.WindUpHardest = std::max(Tackles.WindUpHardest, 0.3f);
		Tackles.LungeTime = std::max(Tackles.LungeTime, 0.05f);
		Tackles.LungeDistance = std::max(Tackles.LungeDistance, 0.f);
		Tackles.Reach = std::max(Tackles.Reach, 0.f);
		Tackles.Recovery = std::max(Tackles.Recovery, 0.f);
		Tackles.Cooldown = std::max(Tackles.Cooldown, 0.f);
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
		const float passes = (float)m_PassesPlayed;
		const float startPass = (float)ClockShrinkStartPass;
		const float midPass = std::max((float)ClockMidPass, startPass + 1.f);
		const float minPass = std::max((float)ClockMinPass, midPass + 1.f);
		if (passes <= startPass)
		{
			return DecisionTimeStart;
		}
		if (passes <= midPass)
		{
			return DecisionTimeStart + (DecisionTimeMid - DecisionTimeStart) * (passes - startPass) / (midPass - startPass);
		}
		if (passes <= minPass)
		{
			return DecisionTimeMid + (DecisionTimeMin - DecisionTimeMid) * (passes - midPass) / (minPass - midPass);
		}
		return DecisionTimeMin;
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
		player.PlaceAt({ ball.x - HoldDistance, ball.y });
		player.SetView(0.f, XMConvertToRadians(-12.f));
		player.OnBeginPlay();	// spawned during BeginPlay, so it does not get the call from the scene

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
		m_Player = object.GetId();
	}

	void GameManagerComponent::OnBeginPlay()
	{
		m_Friends.clear();
		m_Enemies.clear();
		m_Player = GameObject::kInvalidId;
		m_Random.seed(RandomSeed != 0 ? RandomSeed : (unsigned)std::chrono::steady_clock::now().time_since_epoch().count());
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

		// Both teams once; they are moved around from then on. One spare opponent for the later levels.
		SpawnBots(*scene, FriendlyBotTemplate, NumTeammates, "Team-mate", m_Friends);
		SpawnBots(*scene, EnemyBotTemplate, std::min(NumOpponents + 1, NumTeammates), "Opponent", m_Enemies);
		m_Senses.Clear();
		ResetAgents();
		SpawnPlayer(*scene);
		m_Endless = false;
		m_FreePlayEndless = false;
		if (DeadZoneComponent* zone = GetDeadZone())
		{
			zone->GetOwner()->SetActive(false);	// only on the pitch during an ENDLESS run
		}
		if (m_Friends.empty())
		{
			return;
		}

		m_LivesLeft = std::max(NumLives, 1);
		if (StartInMenu)
		{
			// Everything is ready; the main menu decides when it starts.
			PutBotsAway();
			PutBallAtPlayersFeet();
			SetState(State::InMenu);
		}
		else
		{
			RestartDrill();
		}
		GE_LOG("ScanPass: %zu team-mates, %zu opponents", m_Friends.size(), m_Enemies.size());
	}

	void GameManagerComponent::OnEndPlay()
	{
		// The copies were made in play mode; the editor puts the scene back as it was.
		m_StandRows.clear();
		m_StandsBuilt = false;
		m_EndlessStandsShown = false;
		m_HasCorridor = false;
		m_Friends.clear();
		m_Enemies.clear();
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
		for (BotSlot& slot : m_Friends)
		{
			SetBotActive(slot, false);
		}
		for (BotSlot& slot : m_Enemies)
		{
			SetBotActive(slot, false);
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
		// StartLevel is an engine addition for testing the later levels; 1 is the real start.
		m_PassesPlayed = (std::clamp(StartLevel, 1, NumLevels) - 1) * BallsPerLevel;
		m_PassesCompleted = 0;
		m_LivesLeft = std::max(NumLives, 1);
		m_HolderFriend = -1;
		m_HolderEnemy = -1;
		m_Hud = DrillHudState();
		m_FreePlayEndless = false;
		++m_RunNumber;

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

		// Everybody back on the pitch (LayoutBots then decides which opponents this level uses).
		for (BotSlot& slot : m_Friends)
		{
			SetBotActive(slot, true);
		}
		for (BotSlot& slot : m_Enemies)
		{
			SetBotActive(slot, true);
		}

		RollBotTypes();
		LayoutBots(-1, -1);
		GiveBallToPlayer(true);
		ShowResult(DrillMessage::Go, kGoodColor);
		SoundEvents::Post(SoundEvent::Whistle, GetBallLocation(), 0.f);
	}

	void GameManagerComponent::StartFreePlay()
	{
		if (!IsReady())
		{
			return;
		}
		// Nobody else on the pitch. The ball starts at the player's feet but is not held: kick it,
		// chase it, dribble into it.
		m_Endless = false;
		m_FreePlayEndless = FreePlayEndless;
		++m_RunNumber;
		if (DeadZoneComponent* zone = GetDeadZone())
		{
			zone->StopRun();
			zone->GetOwner()->SetActive(false);
		}
		PutBotsAway();
		m_HolderFriend = -1;
		m_HolderEnemy = -1;
		PutBallAtPlayersFeet();
		m_Hud = DrillHudState();
		m_Hud.FreePlay = true;
		// On the endless field: no edge, and between stands the stands repeat both ways (UpdateFreePlay
		// keeps them round the player) with him and the ball between them.
		if (m_FreePlayEndless && EndlessStands)
		{
			BuildStandRows();
		}
		ShowEndlessStands(m_FreePlayEndless && EndlessStands && !m_StandRows.empty());
		if (m_EndlessStandsShown)
		{
			UpdateEndlessStands();
		}
		if (PlayerComponent* player = GetPlayer())
		{
			player->KnocksBall = true;
			player->ClampToArea = !m_FreePlayEndless;
			player->ClampToCorridor = m_EndlessStandsShown && m_HasCorridor;
			player->CorridorSide = m_StandSide;
			player->CorridorCentre = m_CorridorCentre;
			player->CorridorHalfWidth = m_CorridorHalfWidth - kBarrierThickness;
		}
		SetState(State::FreePlay);
	}

	void GameManagerComponent::ReturnToMenu()
	{
		if (!IsReady())
		{
			return;
		}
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
		m_FreePlayEndless = false;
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

	void GameManagerComponent::UpdateFreePlay(float /*deltaSeconds*/)
	{
		// The endless field between stands: the stands follow the player, the ball stays out of them.
		if (m_EndlessStandsShown)
		{
			UpdateEndlessStands();
			KeepBallInCorridor();
		}

		// R fetches the ball, and so does losing it: off into the distance or out of the world.
		const XMFLOAT3 ball = GetBallLocation();
		const bool lost = ball.z < -300.f || Distance2D(Flat(ball), GetPlayerGround()) > 8000.f;
		if (Input::Get().WasKeyPressed(kRestartKey) || lost)
		{
			PutBallAtPlayersFeet();
		}
		m_Hud.FreePlay = true;
		m_Hud.Active = false;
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
		m_DecisionTimeTotal = GetDecisionTime();
		m_DecisionTimeLeft = m_DecisionTimeTotal;
		SetState(State::PlayerHasBall);
	}

	void GameManagerComponent::HandlePlayerKick(float /*powerScale*/)
	{
		// A first-time pass while the ball is still arriving counts just like one from a standing ball.
		if (m_State == State::PlayerHasBall || m_State == State::Returning)
		{
			BeginPass();
		}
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
			return;	// paused (a menu is open)
		}
		m_Time += deltaSeconds;

		// The player knocks a loose ball on, but not the one he is holding. He can dash only with the ball
		// at his feet.
		GetPlayer()->KnocksBall = m_State != State::PlayerHasBall;
		GetPlayer()->CanDash = m_State == State::PlayerHasBall;

		if (m_State == State::InMenu)
		{
			return;
		}
		if (m_State == State::FreePlay)
		{
			UpdateFreePlay(deltaSeconds);
			return;
		}

		UpdateState(deltaSeconds);
		if (m_Endless)
		{
			UpdateEndless(deltaSeconds);
		}
		UpdateBots(deltaSeconds);
		m_ForceTackleEnemy = -1;	// asked for once: the opponent has started it (or could not)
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

	void GameManagerComponent::UpdateTackles()
	{
		// The tackles are the opponents' to decide (FootballAi); winning the ball is the referee's call,
		// made here on the true positions: during a lunge, his foot (Reach beyond his body) reaches the
		// ball, or him. Each lunge is judged once.
		PlayerComponent* player = GetPlayer();
		if (player == nullptr)
		{
			return;
		}
		const XMFLOAT2 feet = player->GetGroundPosition();
		const XMFLOAT3 ball = GetBallLocation();
		for (int i = 0; i < (int)m_Enemies.size(); ++i)
		{
			BotSlot& slot = m_Enemies[(size_t)i];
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
				}
				else if (phase == (int)TacklePhase::FakeRise)
				{
					++m_TackleStats.Fakes;
				}
				else if (phase == (int)TacklePhase::Lunge)
				{
					slot.TackleResolved = false;
				}
				if (slot.TacklePhase == (int)TacklePhase::Lunge && !slot.TackleResolved)
				{
					++m_TackleStats.Missed;
				}
				slot.TacklePhase = phase;
			}
			if (phase != (int)TacklePhase::Lunge || slot.TackleResolved || m_State != State::PlayerHasBall)
			{
				continue;
			}
			const float toBall = std::hypot(ball.x - position.x, ball.y - position.y);
			const float toPlayer = std::hypot(feet.x - position.x, feet.y - position.y);
			const bool reaches = toBall < BotComponent::kCapsuleRadius + Tackles.Reach
				|| toPlayer < BotComponent::kCapsuleRadius + player->CapsuleRadius + 0.5f * Tackles.Reach;
			if (!reaches)
			{
				continue;
			}
			slot.TackleResolved = true;
			if (player->IsInvulnerable())
			{
				++m_TackleStats.Dodged;
				continue;
			}

			// Won: like an interception, it costs a life and he has the ball. "From behind" if the player
			// was looking more than 100 degrees away from him: the tackle he did not see coming.
			++m_TackleStats.Won;
			const float toTackler = XMConvertToDegrees(std::atan2(position.y - feet.y, position.x - feet.x));
			const float off = std::fabs(WrapDegrees(toTackler - XMConvertToDegrees(player->GetYaw() + player->GetScanYaw())));
			SoundEvents::Post(SoundEvent::Tackle, ball, 1.f);
			player->Shake(1.f);
			StopBall();
			m_HolderEnemy = i;
			LoseLife(off > 100.f ? DrillMessage::TackledFromBehind : DrillMessage::Tackled);
			if (m_State != State::GameOver)
			{
				LayoutBots(-1, m_HolderEnemy);
				SetState(State::BotHasBall);
			}
			break;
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
				// Within reach is not enough: it has to know the ball is coming. A pass played while its
				// marker was looking over his shoulder gets past him.
				const BotSlot& enemy = m_Enemies[(size_t)i];
				if (enemy.Active && Distance2D(Flat(ball), GetGroundOf(enemy)) < EnemyReach && IsAwareOfBall(enemy))
				{
					bestEnemy = i;
					break;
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
				m_HolderFriend = bestFriend;
				ShowResult(DrillMessage::PassCompleted, kGoodColor);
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
					LayoutBots(-1, -1);
					GiveBallToPlayer(true);
				}
			}
			break;
		}

		case State::BotHasBall:
		{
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
		// Enough copies for the longer of the two spans: ENDLESS (behind .. ahead) and free play (ahead both ways).
		const float length = prefab::GetStandLength();
		const int copies = (int)std::ceil(std::max(StandsAhead + StandsBehind, 2.f * StandsAhead) / length) + 1;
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

		// ENDLESS: the slots towards the run's back get StandsBehind, the ones towards its front
		// StandsAhead. Free play has no front (he can go either way): StandsAhead both ways.
		float from = playerAlong - StandsAhead;
		float span = 2.f * StandsAhead;
		if (m_Endless)
		{
			const bool forward = m_RunDirection.x * m_StandAxis.x + m_RunDirection.y * m_StandAxis.y >= 0.f;
			from = forward ? playerAlong - StandsBehind : playerAlong - StandsAhead;
			span = StandsAhead + StandsBehind;
		}
		for (const StandRow& row : m_StandRows)
		{
			const int total = (int)row.Copies.size();
			const int count = std::min(total, (int)std::ceil(span / length) + 1);
			if (count <= 0)
			{
				continue;
			}
			// The copies this span does not need are hidden (BuildStandRows made enough for the longer one).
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
		m_Hud.FreePlay = false;
		m_Hud.GameOver = m_State == State::GameOver;
		m_Hud.Level = level;
		m_Hud.EndlessLevel = IsEndlessLevel();
		m_Hud.LivesLeft = m_LivesLeft;
		m_Hud.MaxLives = std::max(NumLives, 1);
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
		if (m_Hud.ResultMessageTimeLeft > 0.f)
		{
			m_Hud.ResultMessageTimeLeft = std::max(m_Hud.ResultMessageTimeLeft - deltaSeconds, 0.f);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Layout: AFootballDrillManager::LayoutBots, the same maths
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::LayoutBots(int keepFriend, int keepEnemy)
	{
		Scene* scene = GetSceneOfOwner();
		const PlayerComponent* playerComponent = GetPlayer();
		if (scene == nullptr || playerComponent == nullptr || m_Friends.empty())
		{
			return;
		}

		// Everything is laid out around the player, relative to where he is looking now.
		const XMFLOAT2 player = GetPlayerGround();
		// ENDLESS: the places open along the run direction, not the way the player looks.
		const float baseYaw = m_Endless ? XMConvertToDegrees(std::atan2(m_RunDirection.y, m_RunDirection.x)) : XMConvertToDegrees(playerComponent->GetYaw());
		const bool zones = m_Endless ? EndlessZoneLayout : ZoneLayout;
		const float spreadHalfAngle = m_Endless ? EndlessSpreadHalfAngle : SpreadHalfAngle;
		const DeadZoneComponent* zone = m_Endless ? GetDeadZone() : nullptr;
		const XMFLOAT2 ballGround = Flat(GetBallLocation());
		const int numFriends = (int)m_Friends.size();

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

		size_t nextAngle = 0;
		for (int i = 0; i < numFriends; ++i)
		{
			if (i == keepFriend || nextAngle >= angles.size())
			{
				continue;
			}
			const float centre = angles[nextAngle++];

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
		const int wantedEnemies = IsEveryoneMarkedLevel() ? NumOpponents + 1 : NumOpponents;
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
		for (BotSlot& slot : m_Friends)
		{
			slot.Type = BotTypes ? (uint8_t)RandomInt(1, football::kFriendTypeCount - 1) : 0;
		}
		for (BotSlot& slot : m_Enemies)
		{
			slot.Type = BotTypes ? (uint8_t)RandomInt(1, football::kEnemyTypeCount - 1) : 0;
		}
		// A team-mate with his arms crossed is in a bad spot because somebody is set to steal it: there are
		// at least as many thieves (E1, E3) as such team-mates, taken from the first opponents (the ones
		// every level puts on the pitch) by turning lane blockers into thieves.
		if (!BotTypes)
		{
			return;
		}
		const auto isThief = [](const BotSlot& slot) { return (EnemyType)slot.Type == EnemyType::SideTrap || (EnemyType)slot.Type == EnemyType::Shadow; };
		const int crossed = (int)std::count_if(m_Friends.begin(), m_Friends.end(), [](const BotSlot& slot) { return (FriendType)slot.Type == FriendType::ArmsCrossed; });
		int thieves = (int)std::count_if(m_Enemies.begin(), m_Enemies.end(), isThief);
		for (BotSlot& slot : m_Enemies)
		{
			if (thieves >= crossed)
			{
				break;
			}
			if (!isThief(slot))
			{
				slot.Type = (uint8_t)(RandomInt(0, 1) == 0 ? EnemyType::SideTrap : EnemyType::Shadow);
				++thieves;
			}
		}
	}

	void GameManagerComponent::ResetAgents()
	{
		// The senses' history goes too: a reaction time from now, the delayed picture would otherwise
		// still show everybody where they stood before the new layout.
		m_Senses.Clear();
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
				football::ResetAgent(bot->GetAgent(), football::GetOpponentTree(), i, seed + 7919u * (uint32_t)(i + 1), m_Time);
				bot->GetAgent().DebugName = bot->GetOwner()->GetName() + " [" + football::ToString((football::EnemyType)m_Enemies[(size_t)i].Type) + "]";
			}
		}
	}

	bool GameManagerComponent::IsAwareOfBall(const BotSlot& enemy) const
	{
		// It must have seen this pass: the ball moving, in the last moment. Having seen it lying at the
		// passer's feet before glancing away does not count.
		const BotComponent* bot = GetBot(enemy);
		const ai::KnownStimulus* ball = bot != nullptr ? bot->GetAiAgent()->Senses.Find(Ball) : nullptr;
		return ball != nullptr && m_Time - ball->LastSeenTime < 0.4 && std::hypot(ball->Velocity.x, ball->Velocity.y) > 100.f;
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
		world.HolderFriend = m_HolderFriend;
		world.HolderEnemy = m_HolderEnemy;
		world.LastPasserFriend = m_LastPasserFriend;
		world.FriendlySpeed = FriendlySpeed * speedScale;
		world.EnemySpeed = EnemySpeed * speedScale;
		world.CloseDownSpeedScale = CloseDownSpeedScale;
		world.TightMarkDistance = TightMarkDistance;
		world.EnemyReach = EnemyReach;
		world.MinPassDistance = MinPassDistance;
		world.MaxPassDistance = MaxPassDistance;
		world.Profile = GetAiProfile();
		world.Tackles = Tackles;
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
		XMFLOAT2 corridorSide = { 0.f, 1.f };
		float corridorCentre = 0.f;
		float corridorHalfWidth = 0.f;
		world.HasCorridor = GetEndlessCorridor(corridorSide, corridorCentre, corridorHalfWidth);
		world.CorridorSide = corridorSide;
		world.CorridorCentre = corridorCentre;
		world.CorridorHalfWidth = corridorHalfWidth - kBarrierThickness;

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
				facts.MarkSide = slot.MarkSide;
				facts.Type = slot.Type;
				if (!facts.Active)
				{
					continue;
				}
				const XMFLOAT2 velocity = bot->GetVelocity();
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
		addTeam(m_Enemies, world.Enemies, kOpponent, kTagOpponent);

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
				if (distance < bestDistance)
				{
					bestDistance = distance;
					world.ReceiverFriend = i;
				}
			}
		}
	}

	void GameManagerComponent::UpdateBots(float deltaSeconds)
	{
		BuildAiWorld();
		const football::AiProfile& profile = GetAiProfile();

		// Everyone who thinks this frame.
		struct Thinker
		{
			BotComponent* Bot;
			bool Opponent;
			uint8_t Type;
		};
		std::vector<Thinker> thinkers;
		for (const BotSlot& slot : m_Friends)
		{
			if (BotComponent* bot = GetBot(slot))
			{
				thinkers.push_back({ bot, false, slot.Type });
			}
		}
		for (const BotSlot& slot : m_Enemies)
		{
			BotComponent* bot = GetBot(slot);
			if (bot != nullptr && slot.Active)
			{
				thinkers.push_back({ bot, true, slot.Type });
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
				if (thinkers[i].Opponent)
				{
					senses.ReactionTime = football::GetEnemyReactionTime((football::EnemyType)thinkers[i].Type, profile);
					senses.VisionHalfAngle = profile.VisionHalfAngle;
					senses.NearSenseRadius = 80.f;	// inside its reach: a ball it has not seen can get past
				}
				else
				{
					// Team-mates are on your side: wide eyes, quick.
					senses.ReactionTime = 0.15f;
					senses.VisionHalfAngle = 110.f;
				}
				agent.Senses.Update(*world.History, now, bot.GetEyePosition(), bot.GetLookYaw(), bot.GetOwner()->GetId());
				agent.Think(&world, deltaSeconds, now);
			}
		};
		const auto thinkStart = std::chrono::steady_clock::now();
		JobSystem* jobs = JobSystem::Get();
		if (jobs != nullptr && ThinkInParallel)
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
				bot.MoveToward(board.Get<XMFLOAT2>(football::keys::MoveTarget), board.Get<float>(football::keys::MoveSpeed));
			}
			else
			{
				bot.StopMoving();
			}
			bot.SetFaceTarget(board.Get<XMFLOAT2>(football::keys::FaceTarget, ballGround));
			bot.SetLookTarget(board.Get<XMFLOAT2>(football::keys::LookTarget, ballGround));
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Save / load
	// ---------------------------------------------------------------------------------------------

	void GameManagerComponent::Save(JsonValue& out, const SerializationContext& /*context*/) const
	{
		out["ball"] = Ball;
		out["friendlyBotTemplate"] = FriendlyBotTemplate;
		out["enemyBotTemplate"] = EnemyBotTemplate;
		out["deadZone"] = DeadZone;

		out["ballsPerLevel"] = BallsPerLevel;
		out["numLevels"] = NumLevels;
		out["numLives"] = NumLives;
		out["startLevel"] = StartLevel;
		out["hideSceneBots"] = HideSceneBots;
		out["startInMenu"] = StartInMenu;
		out["decisionTimeStart"] = DecisionTimeStart;
		out["decisionTimeMid"] = DecisionTimeMid;
		out["decisionTimeMin"] = DecisionTimeMin;
		out["clockShrinkStartPass"] = ClockShrinkStartPass;
		out["clockMidPass"] = ClockMidPass;
		out["clockMinPass"] = ClockMinPass;
		out["numTeammates"] = NumTeammates;
		out["numOpponents"] = NumOpponents;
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

		JsonValue ai = JsonValue::Array();
		for (const football::AiProfile& profile : AiLevels)
		{
			JsonValue level = JsonValue::Object();
			level["reactionTime"] = profile.ReactionTime;
			level["visionHalfAngle"] = profile.VisionHalfAngle;
			level["shoulderCheckInterval"] = profile.ShoulderCheckInterval;
			level["readTheEyes"] = profile.ReadTheEyes;
			level["interceptRange"] = profile.InterceptRange;
			level["getOpenRadius"] = profile.GetOpenRadius;
			ai.Push(std::move(level));
		}
		out["aiLevels"] = std::move(ai);
		out["thinkInParallel"] = ThinkInParallel;
		out["randomSeed"] = (int)RandomSeed;
		out["scanAngle"] = ScanAngle;
		out["scanSpeed"] = ScanSpeed;
		out["eyeHeight"] = EyeHeight;
		out["holdDistance"] = HoldDistance;
		out["botTypes"] = BotTypes;
		{
			JsonValue tackles = JsonValue::Object();
			tackles["enabled"] = Tackles.Enabled;
			tackles["fromLevel"] = Tackles.FromLevel;
			JsonValue byType = JsonValue::Array();
			for (const bool on : Tackles.ByType)
			{
				byType.Push(JsonValue(on));
			}
			tackles["byType"] = std::move(byType);
			tackles["chance"] = Tackles.Chance;
			tackles["fakeChance"] = Tackles.FakeChance;
			tackles["onReceiveDistance"] = Tackles.OnReceiveDistance;
			tackles["receiveWindow"] = Tackles.ReceiveWindow;
			tackles["closeDistance"] = Tackles.CloseDistance;
			tackles["windUp"] = Tackles.WindUp;
			tackles["windUpHardest"] = Tackles.WindUpHardest;
			tackles["lungeTime"] = Tackles.LungeTime;
			tackles["lungeDistance"] = Tackles.LungeDistance;
			tackles["reach"] = Tackles.Reach;
			tackles["recovery"] = Tackles.Recovery;
			tackles["cooldown"] = Tackles.Cooldown;
			tackles["needsToSee"] = Tackles.NeedsToSee;
			out["tackles"] = std::move(tackles);
		}
		out["endlessSpreadHalfAngle"] = EndlessSpreadHalfAngle;
		out["endlessZoneLayout"] = EndlessZoneLayout;
		out["endlessMinZoneGap"] = EndlessMinZoneGap;
		out["endlessStands"] = EndlessStands;
		out["standsAhead"] = StandsAhead;
		out["standsBehind"] = StandsBehind;
		out["freePlayEndless"] = FreePlayEndless;
	}

	void GameManagerComponent::Load(const JsonValue& in, const SerializationContext& /*context*/)
	{
		ReadField(in, "ball", Ball);
		ReadField(in, "friendlyBotTemplate", FriendlyBotTemplate);
		ReadField(in, "enemyBotTemplate", EnemyBotTemplate);
		ReadField(in, "deadZone", DeadZone);

		ReadField(in, "ballsPerLevel", BallsPerLevel);
		ReadField(in, "numLevels", NumLevels);
		ReadField(in, "numLives", NumLives);
		ReadField(in, "startLevel", StartLevel);
		ReadField(in, "hideSceneBots", HideSceneBots);
		ReadField(in, "startInMenu", StartInMenu);
		ReadField(in, "decisionTimeStart", DecisionTimeStart);
		ReadField(in, "decisionTimeMid", DecisionTimeMid);
		ReadField(in, "decisionTimeMin", DecisionTimeMin);
		ReadField(in, "clockShrinkStartPass", ClockShrinkStartPass);
		ReadField(in, "clockMidPass", ClockMidPass);
		ReadField(in, "clockMinPass", ClockMinPass);
		ReadField(in, "numTeammates", NumTeammates);
		ReadField(in, "numOpponents", NumOpponents);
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
		ReadVector(in.Get("returnPassSpeedByLevel"), ReturnPassSpeedByLevel, 5);

		const JsonValue& ai = in.Get("aiLevels");
		for (size_t i = 0; i < 5 && i < ai.Size(); ++i)
		{
			const JsonValue& level = ai.At(i);
			football::AiProfile& profile = AiLevels[i];
			ReadField(level, "reactionTime", profile.ReactionTime);
			ReadField(level, "visionHalfAngle", profile.VisionHalfAngle);
			ReadField(level, "shoulderCheckInterval", profile.ShoulderCheckInterval);
			ReadField(level, "readTheEyes", profile.ReadTheEyes);
			ReadField(level, "interceptRange", profile.InterceptRange);
			ReadField(level, "getOpenRadius", profile.GetOpenRadius);
		}
		ReadField(in, "thinkInParallel", ThinkInParallel);
		int seed = (int)RandomSeed;
		ReadField(in, "randomSeed", seed);
		RandomSeed = (unsigned)std::max(seed, 0);
		ReadField(in, "scanAngle", ScanAngle);
		ReadField(in, "scanSpeed", ScanSpeed);
		ReadField(in, "eyeHeight", EyeHeight);
		ReadField(in, "holdDistance", HoldDistance);
		ReadField(in, "botTypes", BotTypes);
		{
			const JsonValue& tackles = in.Get("tackles");
			ReadField(tackles, "enabled", Tackles.Enabled);
			ReadField(tackles, "fromLevel", Tackles.FromLevel);
			const JsonValue& byType = tackles.Get("byType");
			for (size_t i = 0; i < byType.Size() && i < (size_t)football::kEnemyTypeCount; ++i)
			{
				Tackles.ByType[i] = byType.At(i).AsBool(Tackles.ByType[i]);
			}
			ReadField(tackles, "chance", Tackles.Chance);
			ReadField(tackles, "fakeChance", Tackles.FakeChance);
			ReadField(tackles, "onReceiveDistance", Tackles.OnReceiveDistance);
			ReadField(tackles, "receiveWindow", Tackles.ReceiveWindow);
			ReadField(tackles, "closeDistance", Tackles.CloseDistance);
			ReadField(tackles, "windUp", Tackles.WindUp);
			ReadField(tackles, "windUpHardest", Tackles.WindUpHardest);
			ReadField(tackles, "lungeTime", Tackles.LungeTime);
			ReadField(tackles, "lungeDistance", Tackles.LungeDistance);
			ReadField(tackles, "reach", Tackles.Reach);
			ReadField(tackles, "recovery", Tackles.Recovery);
			ReadField(tackles, "cooldown", Tackles.Cooldown);
			ReadField(tackles, "needsToSee", Tackles.NeedsToSee);
		}
		ReadField(in, "endlessSpreadHalfAngle", EndlessSpreadHalfAngle);
		ReadField(in, "endlessZoneLayout", EndlessZoneLayout);
		ReadField(in, "endlessMinZoneGap", EndlessMinZoneGap);
		ReadField(in, "endlessStands", EndlessStands);
		ReadField(in, "standsAhead", StandsAhead);
		ReadField(in, "standsBehind", StandsBehind);
		ReadField(in, "freePlayEndless", FreePlayEndless);
		OnValidate();
	}
}
