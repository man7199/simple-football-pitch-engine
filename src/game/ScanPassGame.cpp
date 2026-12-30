#include "game/ScanPassGame.h"

#include "ai/TreeLibrary.h"
#include "audio/AudioSystem.h"
#include "editor/Editor.h"
#include "game/AiManager.h"
#include "game/BallComponent.h"
#include "game/BotComponent.h"
#include "game/DeadZoneComponent.h"
#include "game/Figure.h"
#include "game/FootballAi.h"
#include "game/FootballSounds.h"
#include "game/GameInspectors.h"
#include "game/GameManager.h"
#include "game/PlayerComponent.h"
#include "game/PlayerModel.h"
#include "game/Prefabs.h"
#include "game/SoundEvents.h"
#include "editor/ImGuiLayer.h"
#include "core/Log.h"
#include "render/Camera.h"
#include "render/MeshLibrary.h"
#include "render/MeshRenderer.h"
#include "scene/ComponentRegistry.h"
#include "scene/Scene.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge
{
	// ---------------------------------------------------------------------------------------------
	// Start-up
	// ---------------------------------------------------------------------------------------------

	void ScanPassGame::Register()
	{
		// The names are what scene files contain: they must match each class's GetTypeName().
		ComponentRegistry& components = ComponentRegistry::Get();
		components.Register<BallComponent>("Ball");
		components.Register<BotComponent>("Bot");
		components.Register<GameManagerComponent>("Game Manager");
		components.Register<AiManagerComponent>("AI Manager");
		components.Register<DeadZoneComponent>("Dead Zone");
		RegisterGameInspectors();
		// The AI's conditions and actions by name, and its trees as written in code (the engine then
		// loads any saved from the behaviour tree editor, assets/ai/*.tree.json).
		football::RegisterAi(ai::TreeLibrary::Get());
	}

	void ScanPassGame::RegisterMeshes(GpuDevice& device, MeshLibrary& meshes)
	{
		prefab::RegisterMeshes(device, meshes);
	}

	std::vector<SoundDesc> ScanPassGame::GetSounds() const
	{
		return MakeFootballSounds();
	}

	void ScanPassGame::Initialize(const EngineContext& context)
	{
		m_Context = context;
		m_Hud.SetFont(context.Ui != nullptr ? context.Ui->GetHudFont() : nullptr);
	}

	void ScanPassGame::Shutdown()
	{
		playermodel::Shutdown();
	}

	void ScanPassGame::UpdateAssets(Scene& scene)
	{
		if (m_Context.Device != nullptr)
		{
			playermodel::Update(scene, *m_Context.Device);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Editor
	// ---------------------------------------------------------------------------------------------

	void ScanPassGame::CreateStartScene(Scene& scene)
	{
		const MeshLibrary& meshes = *m_Context.Meshes;
		// The pitch runs along X; the goals are at x = +-52.5 m.
		prefab::CreateFootball(scene, meshes, { 0.f, 0.f });
		// One bot per team: the Game Manager's templates (away = blue team-mates, home = red opponents).
		// Play spawns the drill's bots from them; the player stands at the ball.
		prefab::CreateBot(scene, meshes, { -250.f, 0.f }, 0.f, TeamSide::Home);
		prefab::CreateBot(scene, meshes, { 250.f, 0.f }, 180.f, TeamSide::Away);
		prefab::CreateStadiumStands(scene, meshes, m_Context.Grass->GetSettings().FieldSizeY);
		prefab::CreateDeadZone(scene, meshes, { -6500.f, 0.f });	// ENDLESS mode, behind a goal; the Game Manager picks it up
		prefab::CreateGameManager(scene);
		prefab::CreateAiManager(scene);
	}

	int ScanPassGame::UpgradeLoadedScene(Scene& scene)
	{
		// Bots saved before the jointed figure existed are rebuilt as figures.
		int upgraded = 0;
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
			if (object->GetComponent<BotComponent>() != nullptr && renderer != nullptr && !figure::Has(*renderer))
			{
				figure::Build(*renderer, *m_Context.Meshes);
				object->ValidateComponents();	// paints the kit
				++upgraded;
			}
		}
		if (upgraded > 0)
		{
			GE_LOG("Rebuilt %d bot(s) as jointed figures (save the scene to keep it)", upgraded);
		}

		// Stands saved before their side walls were a part of their own get them back.
		int stands = 0;
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
			if (renderer != nullptr && renderer->FindPart(prefab::kSeatsPart) != nullptr && renderer->FindPart(prefab::kStandEndsPart) == nullptr)
			{
				prefab::AddStandEnds(*renderer, *m_Context.Meshes);
				++stands;
			}
		}
		if (stands > 0)
		{
			GE_LOG("Gave %d stand(s) their end walls as a separate part (save the scene to keep it)", stands);
		}

		// Stands saved before shadows existed loaded as ordinary objects: they are scenery.
		int scenery = 0;
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
			if (renderer != nullptr && renderer->FindPart(prefab::kSeatsPart) != nullptr && renderer->Shadow == ShadowCaster::Object)
			{
				renderer->Shadow = ShadowCaster::Scenery;
				++scenery;
			}
		}
		if (scenery > 0)
		{
			GE_LOG("Made %d stand(s) scenery shadow casters (save the scene to keep it)", scenery);
		}

		// A Game Manager saved with the old 200 m of stand ahead gets the new default (the copy moved up
		// from behind appeared close enough to be seen popping in).
		int managers = 0;
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			GameManagerComponent* manager = object->GetComponent<GameManagerComponent>();
			if (manager != nullptr && manager->StandsAhead == 20000.f)
			{
				manager->StandsAhead = GameManagerComponent().StandsAhead;
				++managers;
			}
			// The old team sizes (7 team-mates, 6 opponents) become one per zone: 6 and 5.
			if (manager != nullptr && manager->NumTeammates == 7 && manager->NumOpponents == 6)
			{
				manager->NumTeammates = 6;
				manager->NumOpponents = 5;
				GE_LOG("Teams: 7 team-mates / 6 opponents changed to 6 / 5, one per layout zone (save the scene to keep it)");
				++managers;
			}
		}
		if (managers > 0)
		{
			GE_LOG("ENDLESS: stands ahead raised from 200 m to %.0f m (save the scene to keep it)", GameManagerComponent().StandsAhead / 100.f);
		}

		// The AI's settings moved from the Game Manager to an AI Manager object of their own. A scene
		// saved before that gets one, with the settings it had (the same keys); a scene with a Game
		// Manager and no AI Manager at all gets one with the defaults.
		int aiManagers = 0;
		GameManagerComponent* gameManager = scene.FindComponent<GameManagerComponent>();
		if (gameManager != nullptr && scene.FindComponent<AiManagerComponent>() == nullptr)
		{
			AiManagerComponent& ai = *prefab::CreateAiManager(scene).GetComponent<AiManagerComponent>();
			if (const Json* legacy = gameManager->GetLegacyAiSettings())
			{
				SerializationContext context;
				context.Meshes = m_Context.Meshes;
				ai.Load(*legacy, context);
				GE_LOG("Moved the AI settings from the Game Manager to a new AI Manager object (save the scene to keep it)");
			}
			else
			{
				GE_LOG("Added an AI Manager object with the default AI settings (save the scene to keep it)");
			}
			++aiManagers;
		}
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			if (GameManagerComponent* manager = object->GetComponent<GameManagerComponent>())
			{
				manager->ClearLegacyAiSettings();
			}
		}
		return upgraded + stands + scenery + managers + aiManagers;
	}

	GameObject& ScanPassGame::SpawnBot(Editor& editor, int side, int role)
	{
		const XMFLOAT2 point = editor.FindSpawnPoint();
		// Face the camera, so the new player's front (the visor) is visible.
		GameObject& object = prefab::CreateBot(editor.GetScene(), *m_Context.Meshes, point, editor.GetYawFacingCamera(point), (TeamSide)side, (BotRole)role);
		editor.Select(object.GetId());
		return object;
	}

	void ScanPassGame::DrawCreateMenu(Editor& editor)
	{
		Scene& scene = editor.GetScene();
		const MeshLibrary& meshes = *m_Context.Meshes;
		if (ImGui::MenuItem("Football"))
		{
			editor.Select(prefab::CreateFootball(scene, meshes, editor.FindSpawnPoint()).GetId());
		}
		if (ImGui::MenuItem("Bot (Home)"))
		{
			SpawnBot(editor, (int)TeamSide::Home, (int)BotRole::Outfield);
		}
		if (ImGui::MenuItem("Bot (Away)"))
		{
			SpawnBot(editor, (int)TeamSide::Away, (int)BotRole::Outfield);
		}
		if (ImGui::MenuItem("Goalkeeper (Home)"))
		{
			SpawnBot(editor, (int)TeamSide::Home, (int)BotRole::Goalkeeper);
		}
		if (ImGui::MenuItem("Goalkeeper (Away)"))
		{
			SpawnBot(editor, (int)TeamSide::Away, (int)BotRole::Goalkeeper);
		}
		if (ImGui::MenuItem("Stand (empty seats)"))
		{
			// The front edge where the view meets the ground, the seats facing the camera.
			const XMFLOAT2 point = editor.FindSpawnPoint();
			editor.Select(prefab::CreateStand(scene, meshes, point, editor.GetYawFacingCamera(point), { 0.35f, 0.35f, 0.38f }).GetId());
		}
		if (ImGui::MenuItem("Stands on both touchlines"))
		{
			prefab::CreateStadiumStands(scene, meshes, m_Context.Grass->GetSettings().FieldSizeY);
		}
		if (ImGui::MenuItem("Game Manager"))
		{
			// One is enough: select the one there is.
			if (const GameManagerComponent* existing = scene.FindComponent<GameManagerComponent>())
			{
				editor.Select(existing->GetOwner()->GetId());
			}
			else
			{
				editor.Select(prefab::CreateGameManager(scene).GetId());
			}
		}
		if (ImGui::MenuItem("AI Manager"))
		{
			// One is enough too.
			if (const AiManagerComponent* existing = scene.FindComponent<AiManagerComponent>())
			{
				editor.Select(existing->GetOwner()->GetId());
			}
			else
			{
				editor.Select(prefab::CreateAiManager(scene).GetId());
			}
		}
		if (ImGui::MenuItem("Dead Zone (ENDLESS)"))
		{
			editor.Select(prefab::CreateDeadZone(scene, meshes, editor.FindSpawnPoint()).GetId());
		}
	}

	void ScanPassGame::DrawCreateToolbar(Editor& editor)
	{
		if (ImGui::Button("+ Ball"))
		{
			editor.Select(prefab::CreateFootball(editor.GetScene(), *m_Context.Meshes, editor.FindSpawnPoint()).GetId());
		}
		ImGui::SetItemTooltip("Create a football where the camera looks");
		ImGui::SameLine();
		if (ImGui::Button("+ Home bot"))
		{
			SpawnBot(editor, (int)TeamSide::Home, (int)BotRole::Outfield);
		}
		ImGui::SetItemTooltip("Create a home team player (red)");
		ImGui::SameLine();
		if (ImGui::Button("+ Away bot"))
		{
			SpawnBot(editor, (int)TeamSide::Away, (int)BotRole::Outfield);
		}
		ImGui::SetItemTooltip("Create an away team player (blue)");
	}

	std::string ScanPassGame::GetReadme() const
	{
		// The play controls, as in the project README.
		return
			"How to play\r\n"
			"-----------\r\n"
			"Scan before the ball arrives: glance around, find the free team-mate, pass where you look.\r\n"
			"\r\n"
			"Mouse                    look\r\n"
			"W A S D                  move\r\n"
			"Space                    dash: a burst of speed with the ball at your feet\r\n"
			"Hold left click, let go  charge (0.5 s doubles the power) and kick; look level for a ground\r\n"
			"                         pass, look up to lift it\r\n"
			"Right click              while charging: no kick, a fake pass; opponents may go for it\r\n"
			"Q / E                    glance left / right (scan); a pass goes where you look\r\n"
			"1 / 2 / 3                pick an upgrade (or click it), every few passes from level 5 on\r\n"
			"R                        try again when out of lives\r\n"
			"Esc                      menu (EXIT GAME quits)\r\n";
	}

	const char* ScanPassGame::GetObjectKind(const GameObject& object) const
	{
		if (object.GetComponent<BallComponent>() != nullptr)
		{
			return "ball";
		}
		if (object.GetComponent<GameManagerComponent>() != nullptr || object.GetComponent<AiManagerComponent>() != nullptr)
		{
			return "manager";
		}
		if (object.GetComponent<DeadZoneComponent>() != nullptr)
		{
			return "zone";
		}
		if (const MeshRenderer* renderer = object.GetComponent<MeshRenderer>())
		{
			if (renderer->FindPart(prefab::kSeatsPart) != nullptr)
			{
				return "stand";
			}
		}
		if (const BotComponent* bot = object.GetComponent<BotComponent>())
		{
			return bot->Role == BotRole::Goalkeeper ? "keeper" : "bot";
		}
		return nullptr;
	}

	// ---------------------------------------------------------------------------------------------
	// Play mode
	// ---------------------------------------------------------------------------------------------

	std::string ScanPassGame::GetPlayProblem(const Scene& scene) const
	{
		const GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>();
		if (manager == nullptr)
		{
			return "No Game Manager in the scene (GameObject > Game Manager).";
		}
		return manager->GetSetupProblem();
	}

	void ScanPassGame::OnPlayStarted(Scene& scene)
	{
		const GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>();
		m_Hud.Reset(manager == nullptr || manager->StartInMenu);
	}

	bool ScanPassGame::GetPlayerView(const Scene& scene, PlayerView& out) const
	{
		const GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>();
		const PlayerComponent* player = manager != nullptr ? manager->GetPlayer() : nullptr;
		if (player == nullptr)
		{
			return false;
		}
		// First person: the camera at the player's eye, turned by his look plus the scan glance.
		out.Eye = player->GetEyePosition();
		out.Yaw = player->GetYaw() + player->GetScanYaw();
		out.Pitch = player->GetPitch();
		out.Wider = player->GetWiderView();
		return true;
	}

	void ScanPassGame::SetPlayerViewInUse(Scene& scene, bool firstPerson)
	{
		const GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>();
		if (PlayerComponent* player = manager != nullptr ? manager->GetPlayer() : nullptr)
		{
			player->FirstPerson = firstPerson;
		}
	}

	bool ScanPassGame::DrawPlayUi(Scene& scene, const Camera& camera, bool inputAllowed, bool paused)
	{
		GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>();
		if (manager == nullptr)
		{
			return false;
		}
		m_Hud.Draw(*manager, camera, inputAllowed, paused);
		return m_Hud.ConsumeExitRequest();
	}

	void ScanPassGame::OnGameInputResumed(Scene& scene)
	{
		// The click that closed the menu (or focused the window) is not a kick.
		const GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>();
		if (PlayerComponent* player = manager != nullptr ? manager->GetPlayer() : nullptr)
		{
			player->IgnoreKickUntilReleased();
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Every frame
	// ---------------------------------------------------------------------------------------------

	void ScanPassGame::PrepareGrass(const Scene& scene, GrassRenderer::FrameInputs& inputs, bool playing)
	{
		// Every start and stop of play mode begins with untouched grass.
		if (playing != m_WasPlaying)
		{
			inputs.ClearMemory = true;
			m_Footprints.Reset();
			m_WasPlaying = playing;
		}

		const GrassSettings& grass = m_Context.Grass->GetSettings();
		if (const GameManagerComponent* manager = playing ? scene.FindComponent<GameManagerComponent>() : nullptr)
		{
			// ... and so does every run (as RestartDrill cleared the grass memory in UE).
			if (manager->GetRunNumber() != m_LastRunNumber)
			{
				inputs.ClearMemory = true;
				m_LastRunNumber = manager->GetRunNumber();
			}
			if (const PlayerComponent* player = manager->GetPlayer())
			{
				inputs.MemoryCenter = player->GetGroundPosition();
			}

			// ENDLESS: the field has no edge, and between stands the grass only
			// grows between their fronts.
			if (manager->IsEndlessField())
			{
				inputs.Endless = true;
				XMFLOAT2 side;
				float centre = 0.f;
				float halfWidth = 0.f;
				if (manager->GetEndlessCorridor(side, centre, halfWidth))
				{
					inputs.CorridorSide = side;
					inputs.CorridorCentre = centre;
					inputs.CorridorHalfWidth = halfWidth;
				}
			}

			// ENDLESS: the grass dies behind the zone, and the memory window is pushed a quarter of its
			// size ahead of the player. Then the texels that get recycled as he moves on are the ones the
			// zone has already swallowed.
			if (manager->IsEndlessRun())
			{
				if (const DeadZoneComponent* zone = manager->GetDeadZone())
				{
					const XMFLOAT2 direction = zone->GetDirection();
					inputs.DeadZone = true;
					inputs.DeadZoneNormal = direction;
					inputs.DeadZoneDistance = zone->GetPlaneDistance();
					const float ahead = 0.25f * grass.GetMemoryWorldSize();
					inputs.MemoryCenter.x += direction.x * ahead;
					inputs.MemoryCenter.y += direction.y * ahead;
				}
			}
		}

		// This frame's footprints and ball track.
		GrassFootprints::Settings footprints;
		footprints.WearPerMetre = grass.WearPerMetre;
		footprints.FootprintWear = grass.FootprintWear;
		footprints.GrassHeight = grass.GetMaxBladeHeight();
		m_GrassStamps.clear();
		m_Footprints.Collect(scene, inputs.DeltaTime, footprints, m_GrassStamps);
		inputs.Stamps = &m_GrassStamps;
	}

	void ScanPassGame::PrepareLighting(const Scene& scene, LightingInputs& inputs, bool playing)
	{
		// ENDLESS: the run's direction, so the sun can go ahead of it (Sun and sky settings).
		if (const GameManagerComponent* manager = playing ? scene.FindComponent<GameManagerComponent>() : nullptr)
		{
			inputs.HasHeading = manager->GetRunHeading(inputs.HeadingDegrees);
		}
	}

	void ScanPassGame::UpdateAudio(const Scene& scene, AudioSystem& audio, bool playing, bool frozen)
	{
		// ---- One-shots: what happened this frame, and how hard ----
		// Strength sets the volume and, a little, the pitch (a hard kick is louder and deeper); the
		// jitter makes ten passes in a row sound like ten passes, not one sample ten times.
		for (const SoundEventData& event : SoundEvents::Get())
		{
			const float strength = std::clamp(event.Strength, 0.f, 1.f);
			AudioSystem::PlayParams params;
			params.Positional = true;
			params.Position = event.Position;
			Sound sound = Sound::Kick;
			switch (event.Type)
			{
			case SoundEvent::Kick:
				sound = Sound::Kick;
				params.Volume = 0.35f + 0.65f * strength;
				params.Pitch = 1.1f - 0.25f * strength;
				params.VolumeJitter = 0.05f;
				params.PitchJitter = 0.04f;
				break;
			case SoundEvent::Touch:
				sound = Sound::Touch;
				params.Volume = 0.25f + 0.5f * strength;
				params.Pitch = 1.15f;
				params.PitchJitter = 0.05f;
				break;
			case SoundEvent::Bounce:
				sound = Sound::Bounce;
				params.Volume = 0.15f + 0.85f * strength;
				params.Pitch = 1.05f - 0.1f * strength;
				params.PitchJitter = 0.06f;
				break;
			case SoundEvent::Whistle:
				// The referee is not on the pitch with you: the same level wherever the camera is.
				// The end of a run is a lower, longer-feeling blow.
				sound = Sound::Whistle;
				params.Positional = false;
				params.Volume = 0.7f;
				params.Pitch = strength > 0.5f ? 0.92f : 1.f;
				break;
			case SoundEvent::UiClick:
				sound = Sound::UiClick;
				params.Positional = false;
				params.Volume = 0.6f;
				params.PitchJitter = 0.03f;
				break;
			case SoundEvent::Scuff:
				// Positional on purpose: a crouch behind you is heard behind you.
				sound = Sound::Scuff;
				params.Volume = 0.8f;
				params.PitchJitter = 0.06f;
				params.VolumeJitter = 0.05f;
				break;
			case SoundEvent::Tackle:
				sound = Sound::Tackle;
				params.Volume = 0.5f + 0.5f * strength;
				params.PitchJitter = 0.04f;
				break;
			case SoundEvent::Footstep:
				// Positional on purpose too: the steps of the opponent creeping up behind you come from
				// behind you, louder as he gets closer.
				sound = Sound::Footstep;
				params.Volume = strength;
				params.Pitch = 0.95f;
				params.PitchJitter = 0.08f;
				params.VolumeJitter = 0.1f;
				break;
			}
			audio.Play(ToId(sound), params);
		}
		SoundEvents::Clear();

		// ---- Loops: only while the game runs ----
		if (!playing)
		{
			audio.SilenceLoops();
		}
		else
		{
			// The ball rolling on the grass: louder and brighter the faster it goes, silent in the air.
			const BallComponent* ball = scene.FindComponent<BallComponent>();
			float rollVolume = 0.f;
			float rollPitch = 1.f;
			XMFLOAT3 ballCenter = {};
			if (ball != nullptr)
			{
				ballCenter = ball->GetCenter();
				const bool onGround = ballCenter.z <= ball->GetRestHeight() + 3.f;
				const float speed = std::sqrt(ball->Velocity.x * ball->Velocity.x + ball->Velocity.y * ball->Velocity.y);
				if (onGround && speed > 30.f)
				{
					rollVolume = 0.7f * std::pow(std::clamp(speed / 1200.f, 0.f, 1.f), 0.8f);
					rollPitch = 0.75f + 0.6f * std::clamp(speed / 1800.f, 0.f, 1.f);
				}
			}
			audio.SetLoop(ToId(Sound::RollLoop), rollVolume, rollPitch, &ballCenter);

			// ENDLESS: the zone hums behind the player, louder and higher as it closes in.
			float humVolume = 0.f;
			float humPitch = 1.f;
			XMFLOAT3 humPosition = {};
			const GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>();
			const DeadZoneComponent* zone = manager != nullptr && manager->IsEndlessRun() ? manager->GetDeadZone() : nullptr;
			const PlayerComponent* player = manager != nullptr ? manager->GetPlayer() : nullptr;
			if (zone != nullptr && player != nullptr && zone->IsRunning())
			{
				const XMFLOAT2 ground = player->GetGroundPosition();
				const float gap = std::max(zone->GetGap(ground), 0.f);
				const float closeness = std::clamp(1.f - gap / 2500.f, 0.f, 1.f);
				humVolume = 0.08f + 0.8f * closeness * closeness;
				humPitch = 0.9f + 0.35f * closeness;
				// On the zone's line, straight behind the player: it pans to where the danger is.
				const XMFLOAT2& direction = zone->GetDirection();
				humPosition = { ground.x - direction.x * gap, ground.y - direction.y * gap, 100.f };
			}
			audio.SetLoop(ToId(Sound::ZoneHumLoop), humVolume, humPitch, &humPosition);

			// Wind over the stadium follows the grass's wind (everywhere at once, so not positional).
			const float wind = std::clamp(m_Context.Grass->GetSettings().WindStrength / 0.25f, 0.f, 1.f);
			audio.SetLoop(ToId(Sound::WindLoop), 0.12f + 0.3f * wind, 0.9f + 0.2f * wind, nullptr);
		}

		// Ducking: with the game paused behind a menu, the pitch goes quiet and the menu clicks stay clear.
		audio.SetBusDuck(SoundBus::Effects, frozen ? 0.35f : 1.f);
		audio.SetBusDuck(SoundBus::Ambience, frozen ? 0.6f : 1.f);
	}
}
