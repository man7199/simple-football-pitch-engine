#pragma once

#include "audio/SoundBank.h"
#include "grass/GrassRenderer.h"
#include "render/SkySettings.h"
#include "scene/GameObject.h"

#include <DirectXMath.h>
#include <string>
#include <vector>

namespace ge
{
	class AudioSystem;
	class Camera;
	class Editor;
	class GpuDevice;
	class ImGuiLayer;
	class JobSystem;
	class MeshLibrary;
	class Scene;
	class Window;

	/** The engine's services, handed to the game once at start-up. All outlive the game module. */
	struct EngineContext
	{
		GpuDevice* Device = nullptr;
		Window* AppWindow = nullptr;
		Scene* GameScene = nullptr;
		MeshLibrary* Meshes = nullptr;
		Camera* ViewCamera = nullptr;
		GrassRenderer* Grass = nullptr;
		AudioSystem* Audio = nullptr;
		ImGuiLayer* Ui = nullptr;
		JobSystem* Jobs = nullptr;
	};

	/** Where the game wants the camera in play mode (first person: the player's eyes). */
	struct PlayerView
	{
		DirectX::XMFLOAT3 Eye = {};
		float Yaw = 0.f;		// radians, like Camera
		float Pitch = 0.f;
		float Wider = 0.f;		// degrees more across the screen than the camera's own field of view
	};

	/**
	 * A game, as the engine sees it. The engine (a static library: rendering, grass, scene, audio, AI,
	 * jobs, editor) knows nothing about football; ScanPass is one GameModule, built as the program that
	 * links the engine. The engine calls these at fixed points of start-up and of every frame, and the
	 * game reaches the engine through EngineContext and the engine's public headers.
	 *
	 * The boundary is one-way: game code includes engine headers, never the other way round.
	 *
	 * Start-up order: Register -> RegisterMeshes -> GetSounds -> Initialize -> (scene loaded, or
	 * CreateStartScene). Every frame: UpdateAssets, Scene::Update, then UpdatePlayView/DrawPlayUi in play mode, then
	 * PrepareGrass, PrepareLighting and UpdateAudio.
	 */
	class GameModule
	{
	public:
		virtual ~GameModule() = default;

		// ---- Start-up ----
		/** The game's component types (ComponentRegistry) and their inspectors (editor::RegisterInspector). */
		virtual void Register() = 0;
		/** The meshes its prefabs use, uploaded once. */
		virtual void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes) = 0;
		/** Its sounds, in SoundId order (AudioSystem::Initialize loads them). */
		virtual std::vector<SoundDesc> GetSounds() const = 0;
		virtual void Initialize(const EngineContext& context) = 0;
		virtual void Shutdown() {}

		// ---- Editor ----
		/** The scene to start with when there is no saved one. */
		virtual void CreateStartScene(Scene& scene) = 0;
		/** After a scene file has loaded: bring old objects up to date. Returns how many were changed. */
		virtual int UpgradeLoadedScene(Scene& /*scene*/) { return 0; }
		/** The game's items in the editor's GameObject menu, and its buttons on the Hierarchy toolbar. */
		virtual void DrawCreateMenu(Editor& /*editor*/) {}
		virtual void DrawCreateToolbar(Editor& /*editor*/) {}
		/** A short label for the Hierarchy ("ball", "bot"), or null for "object". */
		virtual const char* GetObjectKind(const GameObject& /*object*/) const { return nullptr; }

		// ---- Export (File > Export game...) ----
		/** The exported game's name: its exe and window title (letters, digits, spaces, '-' and '_'). */
		virtual std::string GetGameName() const { return "Game"; }
		/** How to play, for the exported README.txt: plain ASCII text with CRLF line ends. */
		virtual std::string GetReadme() const { return {}; }

		// ---- Play mode ----
		/** Why Play cannot start (empty when it can); shown next to the Play button. */
		virtual std::string GetPlayProblem(const Scene& /*scene*/) const { return {}; }
		/** Play has started: the scene has been copied and BeginPlay has run. */
		virtual void OnPlayStarted(Scene& /*scene*/) {}
		virtual void OnPlayStopped() {}
		/** The game's own menu is open: the game stands still and gives the mouse back. */
		virtual bool IsMenuOpen() const { return false; }
		/** First person: where the camera goes. False: no player (the camera flies as in the editor). */
		virtual bool GetPlayerView(const Scene& /*scene*/, PlayerView& /*out*/) const { return false; }
		/** Every frame in play: whether the camera is the player's eyes (first person) or the free camera. */
		virtual void SetPlayerViewInUse(Scene& /*scene*/, bool /*firstPerson*/) {}
		/**
		 * After the scene has moved: the HUD and menus (ImGui), drawn for the camera as it is now.
		 * inputAllowed: the keyboard is the game's (no text box has it). Returns true to stop playing.
		 */
		virtual bool DrawPlayUi(Scene& /*scene*/, const Camera& /*camera*/, bool /*inputAllowed*/, bool /*paused*/) { return false; }
		/** The game has the mouse again (a menu closed, the window got the focus back). */
		virtual void OnGameInputResumed(Scene& /*scene*/) {}

		// ---- Every frame, before the scene updates ----
		/**
		 * Loads or swaps what the game draws from files (a player model chosen in the inspector), in
		 * the editor and in play. Uploads to the GPU wait for it: only when something changed.
		 */
		virtual void UpdateAssets(Scene& /*scene*/) {}

		// ---- Every frame, after the scene has updated ----
		/**
		 * What the grass needs from the game: the memory window's centre, the endless field and dead
		 * zone, the footprints. inputs arrives filled with the engine's defaults (camera, delta time).
		 */
		virtual void PrepareGrass(const Scene& /*scene*/, GrassRenderer::FrameInputs& /*inputs*/, bool /*playing*/) {}
		/**
		 * What the lighting needs from the game: the way the player is heading, if there is one (the sun
		 * can go ahead of it: SkySettings). inputs arrives empty.
		 */
		virtual void PrepareLighting(const Scene& /*scene*/, LightingInputs& /*inputs*/, bool /*playing*/) {}
		/** Plays the frame's sounds and sets the loops and ducking. The listener is already at the camera. */
		virtual void UpdateAudio(const Scene& /*scene*/, AudioSystem& /*audio*/, bool /*playing*/, bool /*frozen*/) {}
	};
}
