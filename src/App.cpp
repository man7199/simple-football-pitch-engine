#include "App.h"

#include "GameModule.h"
#include "ai/TreeLibrary.h"
#include "core/Input.h"
#include "core/Json.h"
#include "core/Log.h"
#include "editor/ComponentInspector.h"
#include "render/DebugDraw.h"
#include "render/MeshRenderer.h"
#include "scene/ComponentRegistry.h"

#include "gpu/ShaderCompiler.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <cwchar>
#include <filesystem>

using namespace DirectX;

namespace ge
{
	namespace
	{
		/**
		 * The six planes of a view-projection matrix (Gribb and Hartmann's method), pointing inwards.
		 * With row vectors, clip = v * M, so clip.x = dot(v, column 0) and so on. A point is inside when
		 * -w <= x <= w, -w <= y <= w and 0 <= z <= w, which gives one plane per inequality:
		 * w + x >= 0 is (column 3 + column 0), w - x >= 0 is (column 3 - column 0), ...
		 */
		void ExtractFrustumPlanes(const XMFLOAT4X4& m, shader::float4 outPlanes[6])
		{
			const XMVECTOR column0 = XMVectorSet(m._11, m._21, m._31, m._41);
			const XMVECTOR column1 = XMVectorSet(m._12, m._22, m._32, m._42);
			const XMVECTOR column2 = XMVectorSet(m._13, m._23, m._33, m._43);
			const XMVECTOR column3 = XMVectorSet(m._14, m._24, m._34, m._44);

			const XMVECTOR planes[6] = {
				XMVectorAdd(column3, column0),		// left
				XMVectorSubtract(column3, column0),	// right
				XMVectorAdd(column3, column1),		// bottom
				XMVectorSubtract(column3, column1),	// top
				column2,							// z >= 0: the far plane, with reversed Z
				XMVectorSubtract(column3, column2),	// z <= w: the near plane, with reversed Z
			};

			for (int i = 0; i < 6; ++i)
			{
				// Normalise so dot(normal, p) + w is a distance in cm.
				const XMVECTOR normalized = XMPlaneNormalize(planes[i]);
				XMFLOAT4 plane;
				XMStoreFloat4(&plane, normalized);
				outPlanes[i] = { plane.x, plane.y, plane.z, plane.w };
			}
		}

		shader::float3 ToFloat3(const XMFLOAT3& v)
		{
			return { v.x, v.y, v.z };
		}
	}

	bool App::DetectExportedGame()
	{
		wchar_t exePath[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, exePath, MAX_PATH);
		const std::filesystem::path exeFolder = std::filesystem::path(exePath).parent_path();
		if (!std::filesystem::exists(exeFolder / "game.json"))
		{
			return true;	// the editor
		}
		// Everything (scene, settings, sounds) is found relative to the exe, wherever it was started from.
		m_ExportedGame = true;
		SetCurrentDirectoryW(exeFolder.c_str());
		SetLogFile("log.txt");
		UsePrecompiledShaders((exeFolder / L"shaders" / L"compiled").wstring());

		Json manifest;
		std::string error;
		if (!LoadJsonFile("game.json", manifest, error))
		{
			GE_LOG("game.json: %s", error.c_str());
			return false;
		}
		if (!JsonBool(JsonGet(manifest, "complete"), false))
		{
			GE_LOG("This export did not finish (game.json says so): export the game again from the editor");
			return false;
		}
		const std::string& name = JsonString(JsonGet(manifest, "name"));
		if (!name.empty())
		{
			m_GameTitle.assign(name.begin(), name.end());	// the exporter writes an ASCII name
		}
		GE_LOG("Exported game %s in %s", name.c_str(), PathToUtf8(exeFolder).c_str());
		return true;
	}

	bool App::Initialize(GameModule& game)
	{
		m_Game = &game;
		if (!DetectExportedGame())
		{
			return false;
		}

		// Worker threads first: start-up work (sounds) already uses them. Components reach them through
		// JobSystem::Get(), since nothing hands them the App.
		m_Jobs.Initialize();
		JobSystem::SetGlobal(&m_Jobs);
		GE_LOG("Jobs: %u worker threads", m_Jobs.GetWorkerCount());

		// The component types scene files may contain: the engine's, then the game's.
		ComponentRegistry::Get().Register<MeshRenderer>("Mesh Renderer");
		editor::RegisterEngineInspectors();
		m_Game->Register();

		// Behaviour trees saved from the editor replace the game's trees written in code.
		{
			std::vector<std::string> problems;
			const int loaded = ai::TreeLibrary::Get().LoadFiles(problems);
			if (loaded > 0)
			{
				GE_LOG("Behaviour trees: %d loaded from %s", loaded, ai::TreeLibrary::Get().GetFolder().c_str());
			}
			for (const std::string& problem : problems)
			{
				GE_LOG("Behaviour tree file not used: %s", problem.c_str());
			}
		}

		if (!m_Window.Create(m_GameTitle.c_str(), 1600, 900))
		{
			return false;
		}

#if defined(_DEBUG)
		const bool debugLayer = true;
#else
		// -d3ddebug: the D3D12 debug layer in a Release build too, to see why D3D12 refused something
		// (it needs the Graphics Tools, like a Debug build). The timings are then not representative.
		const bool debugLayer = std::wcsstr(GetCommandLineW(), L"-d3ddebug") != nullptr;
#endif
		if (!m_Device.Initialize(m_Window.GetHandle(), (UINT)m_Window.GetWidth(), (UINT)m_Window.GetHeight(), debugLayer))
		{
			return false;
		}
		m_Profiler.Initialize(m_Device);
		if (m_ExportedGame)
		{
			m_Window.Maximize();	// the swap chain follows at the first resize
		}

		// Saved settings first: the grass layout in them decides the size of the grass buffers.
		Json savedSettings;
		const bool haveSettings = Editor::ReadSettingsFile(savedSettings);
		if (haveSettings)
		{
			m_Grass.EditSettings().Load(JsonGet(savedSettings, "grass"));
		}

		if (!m_SkyPass.Initialize(m_Device) || !m_GroundPass.Initialize(m_Device) || !m_Grass.Initialize(m_Device))
		{
			return false;
		}

		// Start on the compute path; M switches. Mesh shaders need a recent GPU (and driver).
		m_Grass.SetPath(GrassRenderer::Path::Compute);

		// ---- Game objects: meshes (uploaded once), their render pass, the starting scene ----
		m_Meshes.Initialize(m_Device);
		m_Game->RegisterMeshes(m_Device, m_Meshes);
		if (!m_ObjectPass.Initialize(m_Device))
		{
			return false;
		}
		// The sun's shadow map. The saved resolution (applied with the settings below) takes effect at
		// the first frame (Render: ApplySettings).
		if (!m_Shadows.Initialize(m_Device, m_Options.Shadows))
		{
			return false;
		}

		// ---- Sound (optional: without an audio device the game runs silent) ----
		if (!m_Audio.Initialize("assets/sounds/", m_Game->GetSounds(), &m_Jobs))
		{
			GE_LOG("No sound: XAudio2 could not start (no audio device?)");
		}

		// ---- Editor ----
		if (!m_ImGui.Initialize(m_Window, m_Device))
		{
			return false;
		}
		m_Window.SetMessageHook(&ImGuiLayer::HandleMessage);

		EditorContext editorContext;
		editorContext.SceneToEdit = &m_Scene;
		editorContext.Meshes = &m_Meshes;
		editorContext.ViewCamera = &m_Camera;
		editorContext.Grass = &m_Grass;
		editorContext.Profiler = &m_Profiler;
		editorContext.Objects = &m_ObjectPass;
		editorContext.Options = &m_Options;
		editorContext.AppWindow = &m_Window;
		editorContext.Ui = &m_ImGui;
		editorContext.Audio = &m_Audio;
		editorContext.Jobs = &m_Jobs;
		editorContext.Game = m_Game;
		editorContext.Bench = &m_Benchmark;
		m_Editor.Initialize(editorContext);

		EngineContext engineContext;
		engineContext.Device = &m_Device;
		engineContext.AppWindow = &m_Window;
		engineContext.GameScene = &m_Scene;
		engineContext.Meshes = &m_Meshes;
		engineContext.ViewCamera = &m_Camera;
		engineContext.Grass = &m_Grass;
		engineContext.Audio = &m_Audio;
		engineContext.Ui = &m_ImGui;
		engineContext.Jobs = &m_Jobs;
		m_Game->Initialize(engineContext);

		// Start near the centre spot, looking along the halfway line at the ball and the two players
		// (the saved settings move the camera back to where it was).
		m_Camera.SetPosition({ 0.f, -900.f, 260.f });
		m_Camera.SetRotation(XM_PIDIV2, XMConvertToRadians(-12.f));
		if (haveSettings)
		{
			m_Editor.ApplySettings(savedSettings);
		}

		// The saved scene, or the built-in start scene the first time.
		if (!m_Editor.LoadScene())
		{
			if (m_ExportedGame)
			{
				GE_LOG("The exported game has no scene (scenes/Main.scene.json)");
				return false;
			}
			m_Editor.CreateStartScene();
		}

		if (m_ExportedGame)
		{
			// The game as a player sees it: no panels, no debug views, straight into play.
			m_Options.ShowUi = false;
			m_Options.DebugMode = 0;
			m_Options.FreezeCulling = false;
			m_Options.VSync = true;
			return m_Editor.StartExportedGame();
		}

		// The benchmark's plan (Saved/Benchmark.json, if it was saved), and "-benchmark": run it now and quit.
		m_Editor.LoadBenchmarkPlan();
		if (std::wcsstr(GetCommandLineW(), L"-benchmark") != nullptr)
		{
			m_Benchmark.RequestStart();
			m_QuitAfterBenchmark = true;
		}
		PrintHelp();
		return true;
	}

	void App::Shutdown()
	{
		// Settings are saved at every exit; a modified scene goes to the autosave file.
		m_Editor.OnShutdown();

		// GPU work may still reference resources owned by the passes: finish it first.
		m_Device.WaitForIdle();
		m_Window.SetMessageHook(nullptr);
		m_ImGui.Shutdown();
		m_Scene.Clear();			// objects point at meshes: remove them before the meshes go
		if (m_Game != nullptr)
		{
			m_Game->Shutdown();
		}
		m_Audio.Shutdown();
		m_Shadows.Shutdown();
		m_ObjectPass.Shutdown();
		m_Meshes.Shutdown();
		m_Grass.Shutdown();
		m_GroundPass.Shutdown();
		m_SkyPass.Shutdown();
		m_Profiler.Shutdown();
		m_Device.Shutdown();
		m_Window.Destroy();
		JobSystem::SetGlobal(nullptr);
		m_Jobs.Shutdown();
	}

	void App::PrintHelp() const
	{
		GE_LOG("---- grassengine ----");
		GE_LOG("Right mouse + move: look.  W/S A/D: move.  E/Q: up/down.  Shift: fast.  Ctrl: slow.");
		const char* meshState = m_Grass.IsMeshShaderPathAvailable() ? (m_Grass.GetMeshPathNote()[0] == '\0' ? "available" : "available, with less optimised shaders: see the log above")
			: m_Grass.IsMeshShaderSupported() ? "NOT available: its shaders or pipeline failed, see the errors above"
			: "not supported by this GPU";
		GE_LOG("M: compute path / mesh shader path (%s)", meshState);
		GE_LOG("G: grass on/off.  F: freeze culling.  L: debug view (LOD, tiles, normals, shadow cascades).  R: reload shaders.");
		GE_LOG("V: vsync on/off (off for measuring).  H: this help.  Tab: hide the UI.  F2: performance overlay.  F3: AI debug view.  Esc: quit.");
		GE_LOG("Editor: left-click selects an object, drag moves it, Del deletes, Ctrl+D duplicates. GameObject menu creates.");
		GE_LOG("Play (Ctrl+P): mouse looks, WASD moves, Space dashes with the ball, hold left click to kick, Q/E scan, Esc menu, Tab hides the editor.");
	}

	void App::Run()
	{
		while (m_Window.ProcessMessages())
		{
			if (m_Window.ConsumeResize())
			{
				m_Device.Resize((UINT)m_Window.GetWidth(), (UINT)m_Window.GetHeight());
			}

			// Nothing to draw into while minimized; do not spin the CPU either.
			if (m_Window.IsMinimized())
			{
				Sleep(50);
				m_Timer.Tick();
				continue;
			}

			const float deltaSeconds = m_Timer.Tick();
			m_Jobs.BeginFrame();	// the Jobs panel shows the frame before
			m_ImGui.BeginFrame();
			Update(deltaSeconds);

			// The game: its input (only while it has the mouse and keyboard), its objects, then the
			// camera at the player's eye and the HUD drawn for where everything is now.
			Input::CaptureFrom(m_Window, m_Editor.IsGameInputActive());
			m_Game->UpdateAssets(m_Scene);
			m_Scene.Update(m_Editor.IsGameFrozen() ? 0.f : deltaSeconds);
			m_Editor.UpdateGameView(m_ImGui.WantsKeyboard());
			PrepareGrassInputs(deltaSeconds);
			PrepareLighting();
			UpdateAudio(deltaSeconds);
			// Debug shapes from this frame (AI debugger, game code), over the 3D view, then forgotten.
			m_Editor.DrawDebugOverlay();
			DebugDraw::Get().Clear();

			Render();
			UpdateWindowTitle(deltaSeconds);

			m_Window.EndFrame();
		}
	}

	void App::ReloadShaders()
	{
		// Pipelines that the GPU may still be using cannot be released yet.
		m_Device.WaitForIdle();
		const bool sky = m_SkyPass.Reload(m_Device);
		const bool ground = m_GroundPass.Reload(m_Device);
		const bool grass = m_Grass.Reload(m_Device);
		const bool objects = m_ObjectPass.Reload(m_Device);
		GE_LOG("Shader reload: %s", (sky && ground && grass && objects) ? "ok" : "failed, kept the previous shaders (see the errors above)");
	}

	void App::Update(float deltaSeconds)
	{
		m_DeltaSeconds = deltaSeconds;
		m_TimeSeconds += deltaSeconds;

		// While the UI is being used, the 3D view ignores the mouse (over a panel) or the keyboard
		// (typing into a text box), so a click on a button does not also select an object behind it.
		const bool mouseOverUi = m_ImGui.WantsMouse();
		const bool keyboardOverUi = m_ImGui.WantsKeyboard();

		// The benchmark owns the camera and the settings while it runs (and Esc cancels it, not quits).
		const bool benchmarkWasRunning = m_Benchmark.IsRunning();
		UpdateBenchmark();
		const bool benchmarking = benchmarkWasRunning || m_Benchmark.IsRunning();

		// F2: the performance overlay, for recordings (also in an exported game).
		if (!keyboardOverUi && !benchmarking && m_Window.WasKeyPressed(VK_F2))
		{
			m_Options.ShowPerfOverlay = !m_Options.ShowPerfOverlay;
		}

		// An exported game has none of the engine's keys below: only the game's own.
		if (!keyboardOverUi && !m_ExportedGame && !benchmarking)
		{
			// Esc quits the editor. In play mode it is the game's menu key (GameHud).
			if (m_Window.WasKeyPressed(VK_ESCAPE) && !m_Editor.IsPlaying())
			{
				PostQuitMessage(0);
			}
			if (m_Window.WasKeyPressed('V'))
			{
				m_Options.VSync = !m_Options.VSync;
			}
			if (m_Window.WasKeyPressed('H'))
			{
				PrintHelp();
			}
			if (m_Window.WasKeyPressed('G'))
			{
				m_Grass.SetEnabled(!m_Grass.IsEnabled());
			}
			if (m_Window.WasKeyPressed('M'))
			{
				if (m_Grass.IsMeshShaderPathAvailable())
				{
					m_Grass.SetPath(m_Grass.GetPath() == GrassRenderer::Path::Compute ? GrassRenderer::Path::MeshShader : GrassRenderer::Path::Compute);
				}
				else
				{
					GE_LOG("The mesh shader path is not available (see the start-up log)");
				}
			}
			if (m_Window.WasKeyPressed('L'))
			{
				m_Options.DebugMode = (m_Options.DebugMode + 1) % DEBUG_MODE_COUNT;
			}
			if (m_Window.WasKeyPressed('R') && !m_Editor.IsPlaying())	// in play mode R is the game's
			{
				ReloadShaders();
			}
			if (m_Window.WasKeyPressed('F'))
			{
				m_Options.FreezeCulling = !m_Options.FreezeCulling;
			}
		}

		m_Camera.SetAspectRatio((float)m_Device.GetWidth() / (float)m_Device.GetHeight());
		// In play mode the camera is the player's eyes (Editor::UpdateGameView puts it there after the
		// game has moved), unless "Free camera" is ticked: then it flies as in the editor.
		if (!m_Editor.IsGameCameraActive() && !benchmarking)
		{
			m_Camera.Update(m_Window, deltaSeconds, !mouseOverUi, !keyboardOverUi);
		}
		// The mouse is captured (hidden, held in the window) while the camera looks around with the
		// right button, and all the time the game has it: no button to hold for looking in the game.
		const bool gameHasMouse = m_Editor.IsGameInputActive();
		m_Window.SetMouseCaptured(m_Camera.IsLooking() || gameHasMouse);
		// The UI must not react to the hidden cursor.
		m_ImGui.SetMouseEnabled(!m_Camera.IsLooking() && !gameHasMouse);

		if (!benchmarking)
		{
			m_Editor.HandleViewportInput(mouseOverUi, keyboardOverUi);
		}
		m_Editor.Draw(deltaSeconds);
		if (m_Options.ShowPerfOverlay && !benchmarking)
		{
			DrawPerfOverlay();
		}

		// Freeze culling was switched on this frame (key or checkbox): keep the current camera for culling.
		if (m_Options.FreezeCulling && !m_CullingWasFrozen)
		{
			XMStoreFloat4x4(&m_FrozenViewProjection, m_Camera.GetViewProjection());
			m_FrozenCameraPosition = m_Camera.GetPosition();
		}
		m_CullingWasFrozen = m_Options.FreezeCulling;
	}

	void App::PrepareGrassInputs(float deltaSeconds)
	{
		GrassRenderer::FrameInputs& inputs = m_GrassInputs;
		inputs = GrassRenderer::FrameInputs();
		inputs.CameraPosition = m_Options.FreezeCulling ? m_FrozenCameraPosition : m_Camera.GetPosition();
		inputs.MemoryCenter = { inputs.CameraPosition.x, inputs.CameraPosition.y };
		inputs.DeltaTime = m_Editor.IsGameFrozen() ? 0.f : deltaSeconds;
		m_Game->PrepareGrass(m_Scene, inputs, m_Scene.IsPlaying());
	}

	void App::PrepareLighting()
	{
		LightingInputs inputs;
		m_Game->PrepareLighting(m_Scene, inputs, m_Scene.IsPlaying());
		m_SunDirection = m_Options.Sky.GetSunDirection(inputs);
	}

	void App::UpdateAudio(float deltaSeconds)
	{
		// The ears are the camera: the player's eyes in play mode, the editor camera otherwise.
		XMFLOAT3 forward;
		XMStoreFloat3(&forward, m_Camera.GetForward());
		m_Audio.SetListener(m_Camera.GetPosition(), forward, { 0.f, 0.f, 1.f });

		const bool playing = m_Scene.IsPlaying();
		m_Game->UpdateAudio(m_Scene, m_Audio, playing, playing && m_Editor.IsGameFrozen());
		m_Audio.Update(deltaSeconds);
	}

	void App::FillFrameConstants(shader::FrameConstants& constants) const
	{
		constants = {};

		XMStoreFloat4x4(&constants.ViewProjection, m_Camera.GetViewProjection());
		constants.CameraPosition = ToFloat3(m_Camera.GetPosition());

		if (m_Options.FreezeCulling)
		{
			constants.CullViewProjection = m_FrozenViewProjection;
			constants.CullCameraPosition = ToFloat3(m_FrozenCameraPosition);
		}
		else
		{
			constants.CullViewProjection = constants.ViewProjection;
			constants.CullCameraPosition = constants.CameraPosition;
		}
		ExtractFrustumPlanes(constants.CullViewProjection, constants.CullFrustumPlanes);

		XMFLOAT3 right;
		XMStoreFloat3(&right, m_Camera.GetRight());
		constants.CameraRight = ToFloat3(right);

		constants.Time = m_TimeSeconds;
		constants.DeltaTime = m_DeltaSeconds;
		constants.DebugMode = m_Options.DebugMode;

		// The sun: the Sun and sky settings (an afternoon sun at an angle across the pitch, or ahead of the
		// ENDLESS run), worked out in PrepareLighting.
		constants.SunDirection = ToFloat3(m_SunDirection);
		constants.SunColor = { 3.2f, 3.0f, 2.75f };
		constants.SkyColor = { 0.30f, 0.42f, 0.62f };
		constants.GroundBounceColor = { 0.05f, 0.08f, 0.03f };
		constants.Exposure = 1.f;

		constants.ViewportSize = { (float)m_Device.GetWidth(), (float)m_Device.GetHeight() };
		// Pixels covered by 1 cm seen from 1 cm away: viewport height / (2 tan(fov / 2)). Divide by a
		// distance to get pixels per cm there (the grass uses it to know how big a blade is on screen).
		constants.PixelsPerCm = (float)m_Device.GetHeight() / (2.f * std::tan(0.5f * m_Camera.GetVerticalFov()));
		constants.InvViewportSize = { 1.f / (float)m_Device.GetWidth(), 1.f / (float)m_Device.GetHeight() };

		// The sun's shadow cascades (fitted in Render, before this is called).
		m_Shadows.FillFrameConstants(constants);
	}

	void App::Render()
	{
		// If the grass needed more blade memory last frame, grow it now, between frames. The same for a
		// new shadow map size.
		m_Grass.ApplyPendingResize(m_Device);
		m_Options.Shadows.Validate();
		m_Shadows.ApplySettings(m_Device, m_Options.Shadows);

		ID3D12GraphicsCommandList6* commandList = m_Device.BeginFrame();
		const UINT frameIndex = m_Device.GetFrameIndex();

		// The GPU has finished the frame that last used this slot: its timings and counters are ready.
		m_Profiler.BeginFrame(commandList, frameIndex);
		m_Grass.ReadStats(frameIndex);
		// The overlay's graph: this frame's wall time and the newest GPU frame time.
		{
			float gpuFrame = 0.f;
			for (const GpuProfiler::Result& result : m_Profiler.GetLastFrame())
			{
				if (result.Name == "Frame")
				{
					gpuFrame = result.Milliseconds;
				}
			}
			if (gpuFrame > 0.f)
			{
				m_PerfOverlay.AddFrame(m_DeltaSeconds * 1000.f, gpuFrame);
			}
		}
		if (m_Benchmark.IsRunning())
		{
			// The GPU times and blade counts of the frame that last used this slot (two frames ago).
			Benchmark::Sample sample;
			for (const GpuProfiler::Result& result : m_Profiler.GetLastFrame())
			{
				sample.GpuMilliseconds.emplace_back(result.Name, result.Milliseconds);
			}
			sample.CpuMilliseconds = m_DeltaSeconds * 1000.f;
			if (m_Grass.IsEnabled())
			{
				sample.NearBlades = m_Grass.GetStats().NearBlades;
				sample.FarBlades = m_Grass.GetStats().FarBlades;
			}
			m_Benchmark.AddSample(sample);
		}
		const int frameScope = m_Profiler.Begin(commandList, "Frame");

		// ---- Constants for this frame ----
		m_Shadows.PrepareFrame(m_Camera, m_SunDirection, m_Options.Shadows);
		shader::FrameConstants frameConstants;
		FillFrameConstants(frameConstants);
		UploadAllocator& upload = m_Device.GetUploadAllocator();
		const D3D12_GPU_VIRTUAL_ADDRESS frameAddress = upload.PushConstants(frameConstants);

		XMFLOAT4X4 projection;
		XMStoreFloat4x4(&projection, m_Camera.GetProjection());
		const D3D12_GPU_VIRTUAL_ADDRESS grassAddress = m_Grass.UploadConstants(upload, projection, m_GrassInputs);

		// ---- Grass culling and generation (compute, before the render pass) ----
		m_Grass.RecordPrepare(commandList, m_Profiler, frameAddress);

		// ---- The sun's shadow map: every caster, drawn from the sun, once per cascade it reaches ----
		// The casters use their usual vertex shaders; only ViewProjection in their frame constants is the
		// cascade's. The grass blades are the ones just generated for the camera.
		m_ObjectPass.ResetShadowDrawCount();
		if (m_Shadows.IsActive())
		{
			GpuProfileScope scope(m_Profiler, commandList, "Shadows");
			const ShadowSettings& shadows = m_Options.Shadows;
			m_Shadows.BeginPass(commandList);
			for (int cascade = 0; cascade < m_Shadows.GetCascadeCount(); ++cascade)
			{
				shader::FrameConstants cascadeConstants = frameConstants;
				cascadeConstants.ViewProjection = m_Shadows.GetCascade(cascade).ViewProjection;
				cascadeConstants.ShadowPass = 1;
				const D3D12_GPU_VIRTUAL_ADDRESS cascadeAddress = upload.PushConstants(cascadeConstants);

				m_Shadows.BeginCascade(commandList, cascade);
				m_ObjectPass.RenderShadow(commandList, upload, cascadeAddress, m_Scene, m_Shadows.GetCascade(cascade), shadows.ObjectsCast, shadows.SceneryCast);
				if (shadows.GrassCasts && cascade < shadows.GrassCascades)
				{
					m_Grass.RecordShadow(commandList, cascadeAddress);
				}
			}
			m_Shadows.EndPass(commandList);
		}
		const D3D12_GPU_DESCRIPTOR_HANDLE shadowMap = m_Shadows.GetSrvTable();

		// ---- Render pass ----
		// The 3D scene goes into the multisampled scene target; it is resolved into the back buffer at the end.
		const D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_Device.GetSceneRtv();
		const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_Device.GetDepthDsv();

		// Sky colour, in linear space (the sRGB render target converts it). The sky pass paints over it.
		commandList->ClearRenderTargetView(rtv, GpuDevice::kSceneClearColor, 0, nullptr);
		commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, GpuDevice::kDepthClearValue, 0, 0, nullptr);
		commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

		const D3D12_VIEWPORT viewport = { 0.f, 0.f, (float)m_Device.GetWidth(), (float)m_Device.GetHeight(), 0.f, 1.f };
		const D3D12_RECT scissor = { 0, 0, (LONG)m_Device.GetWidth(), (LONG)m_Device.GetHeight() };
		commandList->RSSetViewports(1, &viewport);
		commandList->RSSetScissorRects(1, &scissor);

		// The sky first, over the whole screen and without depth: everything else is drawn over it.
		{
			GpuProfileScope scope(m_Profiler, commandList, "Sky");
			m_SkyPass.Render(commandList, upload, frameAddress, m_Camera.GetViewProjection(), m_Options.Sky);
		}

		{
			GpuProfileScope scope(m_Profiler, commandList, "Ground");
			m_GroundPass.Render(commandList, frameAddress, grassAddress, shadowMap);
		}
		// Objects before the grass: grass hidden behind a player then fails the depth test early.
		{
			GpuProfileScope scope(m_Profiler, commandList, "Objects");
			m_ObjectPass.Render(commandList, upload, frameAddress, m_Scene, m_Editor.GetSelection(), shadowMap);
		}
		m_Grass.RecordDraw(commandList, m_Profiler, frameAddress, shadowMap);
		m_Grass.RecordStatsReadback(commandList, frameIndex);

		// Average the MSAA samples into the back buffer.
		{
			GpuProfileScope scope(m_Profiler, commandList, "Resolve");
			m_Device.ResolveSceneToBackBuffer(commandList);
		}

		// The UI last, on top of everything, without depth.
		{
			GpuProfileScope scope(m_Profiler, commandList, "UI");
			m_ImGui.Render(commandList, m_Device);
		}

		m_Profiler.End(commandList, frameScope);
		m_Profiler.EndFrame(commandList);
		m_Device.EndFrame(m_Options.VSync);
		m_Benchmark.EndFrame();
	}

	// ---------------------------------------------------------------------------------------------
	// Benchmark
	// ---------------------------------------------------------------------------------------------

	void App::DrawPerfOverlay()
	{
		PerfOverlay::Inputs inputs;
		inputs.GpuName = m_Device.GetAdapterName();
		inputs.Width = m_Device.GetWidth();
		inputs.Height = m_Device.GetHeight();
		inputs.MsaaSamples = GpuDevice::kMsaaSamples;
#if defined(_DEBUG)
		inputs.Build = "Debug";
#else
		inputs.Build = "Release";
#endif
		inputs.VSync = m_Options.VSync;
		for (const GpuProfiler::Result& result : m_Profiler.GetResults())
		{
			inputs.Passes.emplace_back(result.Name, result.Milliseconds);
		}
		inputs.GrassEnabled = m_Grass.IsEnabled();
		inputs.NearBlades = m_Grass.GetStats().NearBlades;
		inputs.FarBlades = m_Grass.GetStats().FarBlades;
		const bool meshPath = m_Grass.GetPath() == GrassRenderer::Path::MeshShader;
		inputs.GrassPath = meshPath ? "mesh shader path" : "compute path";
		if (meshPath && m_Grass.GetMeshPathNote()[0] != '\0')
		{
			inputs.Note = std::string("mesh path shaders: ") + m_Grass.GetMeshPathNote();
		}
		m_PerfOverlay.Draw(inputs, (PerfOverlay::Corner)std::clamp(m_Options.PerfOverlayCorner, 0, 3), m_Options.PerfOverlayScale);
	}

	void App::UpdateBenchmark()
	{
		if (m_Benchmark.IsRunning() && (m_Window.WasKeyPressed(VK_ESCAPE) || m_Benchmark.WasCancelRequested()))
		{
			GE_LOG("Benchmark cancelled");
			m_Benchmark.Cancel();
		}
		if (m_Benchmark.ConsumeFinished())
		{
			FinishBenchmark();
			return;
		}
		if (!m_Benchmark.IsRunning())
		{
			if (m_Benchmark.ConsumeStartRequest())
			{
				StartBenchmark();
			}
			if (!m_Benchmark.IsRunning())
			{
				return;
			}
		}

		// A new step: its settings, from the editor's own each time (one setup's changes must not leak
		// into the next). Setups this GPU cannot run are skipped.
		while (m_Benchmark.IsRunning() && m_Benchmark.IsStepStarting())
		{
			const Benchmark::Setup& setup = m_Benchmark.GetCurrentSetup();
			if (setup.MeshShaderPath.value_or(false) && !m_Grass.IsMeshShaderPathAvailable())
			{
				GE_LOG("Benchmark: %s skipped (no mesh shaders)", setup.Name.c_str());
				m_Benchmark.SkipCurrentStep();
				continue;
			}
			ApplyBenchmarkSetup(setup);
			break;
		}
		if (m_Benchmark.ConsumeFinished())
		{
			FinishBenchmark();
			return;
		}

		// Every frame: the shot's still camera, and nothing else on screen or in the way of the timing.
		const Benchmark::Shot& shot = m_Benchmark.GetCurrentShot();
		m_Camera.SetPosition(shot.Position);
		m_Camera.SetRotation(XMConvertToRadians(shot.YawDegrees), XMConvertToRadians(shot.PitchDegrees));
		m_Options.ShowUi = false;
		m_Options.VSync = false;
		m_Options.DebugMode = DEBUG_MODE_NONE;
		m_Options.FreezeCulling = false;
	}

	void App::StartBenchmark()
	{
		if (m_Editor.IsPlaying())
		{
			GE_LOG("Benchmark: stop playing first");
			return;
		}
		m_BenchmarkRestore.Options = m_Options;
		m_BenchmarkRestore.GrassPath = m_Grass.GetPath();
		m_BenchmarkRestore.GrassEnabled = m_Grass.IsEnabled();
		m_BenchmarkRestore.CameraPosition = m_Camera.GetPosition();
		m_BenchmarkRestore.CameraYaw = m_Camera.GetYaw();
		m_BenchmarkRestore.CameraPitch = m_Camera.GetPitch();

		Benchmark::Context context;
		context.GpuName = m_Device.GetAdapterName();
		context.Width = m_Device.GetWidth();
		context.Height = m_Device.GetHeight();
#if defined(_DEBUG)
		context.Configuration = "Debug";
#else
		context.Configuration = "Release";
#endif
		context.MeshShadersAvailable = m_Grass.IsMeshShaderPathAvailable();
		context.MeshPathNote = m_Grass.GetMeshPathNote();
		if (m_Benchmark.Start(context))
		{
			GE_LOG("Benchmark: %d steps (Esc cancels)", m_Benchmark.GetStepCount());
		}
		else if (m_QuitAfterBenchmark)
		{
			PostQuitMessage(0);
		}
	}

	void App::ApplyBenchmarkSetup(const Benchmark::Setup& setup)
	{
		m_Options = m_BenchmarkRestore.Options;
		m_Grass.SetPath(m_BenchmarkRestore.GrassPath);
		m_Grass.SetEnabled(m_BenchmarkRestore.GrassEnabled);

		if (setup.MeshShaderPath.has_value())
		{
			m_Grass.SetPath(*setup.MeshShaderPath ? GrassRenderer::Path::MeshShader : GrassRenderer::Path::Compute);
		}
		if (setup.Grass.has_value())
		{
			m_Grass.SetEnabled(*setup.Grass);
		}
		ShadowSettings& shadows = m_Options.Shadows;
		shadows.Enabled = setup.Shadows.value_or(shadows.Enabled);
		shadows.ObjectsCast = setup.ShadowObjects.value_or(shadows.ObjectsCast);
		shadows.SceneryCast = setup.ShadowScenery.value_or(shadows.SceneryCast);
		shadows.GrassCasts = setup.ShadowGrass.value_or(shadows.GrassCasts);
		shadows.Resolution = setup.ShadowResolution.value_or(shadows.Resolution);
		shadows.CascadeCount = setup.ShadowCascades.value_or(shadows.CascadeCount);
		shadows.Validate();
	}

	void App::FinishBenchmark()
	{
		m_Options = m_BenchmarkRestore.Options;
		m_Grass.SetPath(m_BenchmarkRestore.GrassPath);
		m_Grass.SetEnabled(m_BenchmarkRestore.GrassEnabled);
		m_Camera.SetPosition(m_BenchmarkRestore.CameraPosition);
		m_Camera.SetRotation(m_BenchmarkRestore.CameraYaw, m_BenchmarkRestore.CameraPitch);

		if (!m_Benchmark.GetResults().empty())
		{
			const std::time_t now = std::time(nullptr);
			std::tm local = {};
			localtime_s(&local, &now);
			char timestamp[32];
			std::strftime(timestamp, sizeof(timestamp), "%Y-%m-%d_%H-%M-%S", &local);
			const std::filesystem::path folder = m_Benchmark.WriteFiles(std::filesystem::absolute("Saved/Benchmarks"), timestamp);
			m_Benchmark.SetLastFolder(folder);
			GE_LOG("%s", m_Benchmark.MakeReport().c_str());
			if (!folder.empty())
			{
				GE_LOG("Benchmark results: %s", PathToUtf8(folder).c_str());
			}
		}
		if (m_QuitAfterBenchmark)
		{
			PostQuitMessage(0);
		}
	}

	void App::UpdateWindowTitle(float deltaSeconds)
	{
		if (m_ExportedGame)
		{
			return;		// just the game's name
		}
		m_TitleTimer += deltaSeconds;
		++m_TitleFrames;
		if (m_TitleTimer < 0.5f)
		{
			return;
		}

		const float frameMs = 1000.f * m_TitleTimer / (float)m_TitleFrames;
		m_TitleTimer = 0.f;
		m_TitleFrames = 0;

		if (m_Benchmark.IsRunning())
		{
			// The progress (the panels are hidden while it runs). The names are ASCII in the default plan.
			const std::string setup = m_Benchmark.GetCurrentSetup().Name;
			const std::string shot = m_Benchmark.GetCurrentShot().Name;
			wchar_t title[512];
			swprintf_s(title, L"grassengine  |  BENCHMARK %d / %d (%.0f%%): %hs - %hs%ls  |  Esc cancels",
				m_Benchmark.GetStepIndex() + 1, m_Benchmark.GetStepCount(), m_Benchmark.GetProgress() * 100.f, setup.c_str(), shot.c_str(),
				m_Benchmark.IsMeasuring() ? L" (measuring)" : L" (warming up)");
			m_Window.SetTitle(title);
			return;
		}

		const GrassRenderer::Stats& stats = m_Grass.GetStats();
		const bool meshPath = m_Grass.GetPath() == GrassRenderer::Path::MeshShader;
		const float grassMs = m_Profiler.GetMilliseconds("Grass.Cull")
			+ (meshPath ? m_Profiler.GetMilliseconds("Grass.Mesh") : m_Profiler.GetMilliseconds("Grass.Generate") + m_Profiler.GetMilliseconds("Grass.Draw"));

		static const wchar_t* debugNames[DEBUG_MODE_COUNT] = { L"", L"  |  view: LOD", L"  |  view: tiles", L"  |  view: normals", L"  |  view: shadow cascades" };

		wchar_t title[512];
		swprintf_s(title,
			L"grassengine  |  %.2f ms (%.0f fps)  GPU %.2f ms  |  grass %s %.2f ms (cull %.2f, %s %.2f)  |  blades %.0fk near, %.0fk far  |  tiles %u/%u/%u/%u/%u%s%s%s",
			frameMs, 1000.f / frameMs, m_Profiler.GetMilliseconds("Frame"),
			meshPath ? L"[mesh shader]" : L"[compute]", m_Grass.IsEnabled() ? grassMs : 0.f,
			m_Profiler.GetMilliseconds("Grass.Cull"),
			meshPath ? L"AS+MS" : L"gen+draw",
			meshPath ? m_Profiler.GetMilliseconds("Grass.Mesh") : m_Profiler.GetMilliseconds("Grass.Generate") + m_Profiler.GetMilliseconds("Grass.Draw"),
			stats.NearBlades / 1000.f, stats.FarBlades / 1000.f,
			stats.TilesPerLod[0], stats.TilesPerLod[1], stats.TilesPerLod[2], stats.TilesPerLod[3], stats.TilesPerLod[4],
			m_Options.VSync ? L"  |  vsync" : L"",
			m_Options.FreezeCulling ? L"  |  CULLING FROZEN" : L"",
			debugNames[m_Options.DebugMode]);
		m_Window.SetTitle(title);
	}
}
