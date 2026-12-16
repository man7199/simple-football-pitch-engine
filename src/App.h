#pragma once

#include "audio/AudioSystem.h"
#include "core/JobSystem.h"
#include "core/Timer.h"
#include "core/Window.h"
#include "editor/Benchmark.h"
#include "editor/Editor.h"
#include "editor/PerfOverlay.h"
#include "editor/ImGuiLayer.h"
#include "gpu/GpuDevice.h"
#include "gpu/GpuProfiler.h"
#include "gpu/ShaderTypes.h"
#include "grass/GrassRenderer.h"
#include "render/Camera.h"
#include "render/GroundPass.h"
#include "render/MeshLibrary.h"
#include "render/ObjectPass.h"
#include "render/ShadowPass.h"
#include "render/SkyPass.h"
#include "render/RenderOptions.h"
#include "scene/Scene.h"

namespace ge
{
	class GameModule;

	/**
	 * The engine's program shell: owns the window, the GPU device, the job system, the scene, the camera,
	 * the render passes, audio and the editor, and runs the main loop. The game is a GameModule handed
	 * to Initialize; the engine calls it at fixed points (GameModule.h) and never includes game code.
	 *
	 * One frame:
	 *   1. ProcessMessages   - keyboard, mouse, resizing
	 *   2. ImGui BeginFrame  - the UI starts collecting this frame's widgets
	 *   3. Update(dt)        - hotkeys, camera, editor (panels, picking, dragging)
	 *   4. Scene::Update(dt) - game objects' components, with the game's input (core/Input); dt is 0
	 *                          while the game is paused or one of its menus is open
	 *   4b. UpdateGameView   - play mode: the camera at the player's eye, the game's HUD and menus
	 *   4c. game hooks       - GameModule::PrepareGrass, UpdateAudio; the debug-draw overlay
	 *   5. Render()          - frame constants, grass culling/generation, ground, objects, grass, UI, present
	 *
	 * Keys: right mouse + WASD/QE fly (Shift fast, Ctrl slow), M compute/mesh shader path, G grass on/off,
	 * F freeze culling, L debug view, R reload shaders, V vsync, H help, Tab hide UI, Esc quit
	 * (in play mode Esc opens the game's menu instead; Tab still hides the editor).
	 * Editor: left-click selects, drag moves, Del deletes, Ctrl+D duplicates.
	 */
	class App
	{
	public:
		/** game must outlive the App (Shutdown included). */
		bool Initialize(GameModule& game);
		void Run();
		void Shutdown();

	private:
		void Update(float deltaSeconds);
		void Render();
		void FillFrameConstants(shader::FrameConstants& constants) const;
		void UpdateWindowTitle(float deltaSeconds);
		void ReloadShaders();
		void PrintHelp() const;
		/** After the game has moved: the grass's camera and time, then the game's part (GameModule::PrepareGrass). */
		void PrepareGrassInputs(float deltaSeconds);
		/** The sun for this frame: the Sun and sky settings, with the heading the game reports. */
		void PrepareLighting();
		/** The listener at the camera, then the game's sounds (GameModule::UpdateAudio), then the mixer. */
		void UpdateAudio(float deltaSeconds);

		Window m_Window;
		GpuDevice m_Device;
		GpuProfiler m_Profiler;
		Timer m_Timer;
		JobSystem m_Jobs;
		AudioSystem m_Audio;
		GameModule* m_Game = nullptr;

		Camera m_Camera;
		SkyPass m_SkyPass;
		GroundPass m_GroundPass;
		GrassRenderer m_Grass;
		MeshLibrary m_Meshes;
		ObjectPass m_ObjectPass;
		ShadowPass m_Shadows;
		Scene m_Scene;

		ImGuiLayer m_ImGui;
		Editor m_Editor;
		/**
		 * An exported game (File > Export game...): a game.json next to the exe. It reads its files from the
		 * exe's folder and its shaders precompiled, starts straight into play with the editor hidden and its
		 * keys off, and quits when the game exits. Set by DetectExportedGame, first thing at start-up.
		 */
		bool m_ExportedGame = false;

		// ---- Benchmark (Window > Benchmark, or -benchmark on the command line) ----
		/** Each frame, before anything reads the camera or the settings: starts, steps, cancels, finishes. */
		void UpdateBenchmark();
		void StartBenchmark();
		void ApplyBenchmarkSetup(const Benchmark::Setup& setup);
		/** Puts the editor's settings and camera back and writes the files. */
		void FinishBenchmark();
		Benchmark m_Benchmark;
		PerfOverlay m_PerfOverlay;
		void DrawPerfOverlay();
		bool m_QuitAfterBenchmark = false;
		struct BenchmarkRestore
		{
			RenderOptions Options;
			GrassRenderer::Path GrassPath = GrassRenderer::Path::Compute;
			bool GrassEnabled = true;
			DirectX::XMFLOAT3 CameraPosition = {};
			float CameraYaw = 0.f;
			float CameraPitch = 0.f;
		} m_BenchmarkRestore;
		std::wstring m_GameTitle = L"grassengine";
		/** False for an export that did not finish (the reason is logged). */
		bool DetectExportedGame();

		RenderOptions m_Options;
		float m_TimeSeconds = 0.f;
		float m_DeltaSeconds = 0.f;

		// Freeze culling (F): culling and LOD keep using this camera while you fly around and look at
		// what was culled. Captured when RenderOptions::FreezeCulling switches on.
		bool m_CullingWasFrozen = false;
		DirectX::XMFLOAT4X4 m_FrozenViewProjection = {};
		DirectX::XMFLOAT3 m_FrozenCameraPosition = {};

		// What the grass needs each frame (the game adds the endless field, dead zone and footprints).
		GrassRenderer::FrameInputs m_GrassInputs;
		DirectX::XMFLOAT3 m_SunDirection = { 0.f, 0.f, 1.f };

		// Frame time shown in the title bar, averaged over half a second.
		float m_TitleTimer = 0.f;
		int m_TitleFrames = 0;
	};
}
