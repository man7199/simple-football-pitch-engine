#pragma once

#include "core/JsonFwd.h"
#include "editor/GameExporter.h"
#include "editor/TreeEditor.h"
#include "scene/GameObject.h"
#include "scene/Scene.h"

#include <DirectXMath.h>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace ge
{
	class AudioSystem;
	class Benchmark;
	class Camera;
	class GameModule;
	class GpuProfiler;
	class GrassRenderer;
	class ImGuiLayer;
	class MeshLibrary;
	class JobSystem;
	class ObjectPass;
	class Scene;
	class Window;
	struct RenderOptions;

	/** What the editor works on. All owned by App and alive as long as the editor. */
	struct EditorContext
	{
		Scene* SceneToEdit = nullptr;
		MeshLibrary* Meshes = nullptr;
		Camera* ViewCamera = nullptr;
		GrassRenderer* Grass = nullptr;
		GpuProfiler* Profiler = nullptr;
		const ObjectPass* Objects = nullptr;
		RenderOptions* Options = nullptr;
		Window* AppWindow = nullptr;		// mouse capture while playing
		ImGuiLayer* Ui = nullptr;			// the HUD's font
		AudioSystem* Audio = nullptr;		// volumes (Audio panel); may have no device
		JobSystem* Jobs = nullptr;			// the Jobs panel's timeline
		GameModule* Game = nullptr;			// the game: its create menu, play mode, HUD
		Benchmark* Bench = nullptr;			// Window > Benchmark: the plan, the run button, the results
	};

	/**
	 * The in-engine editor, drawn with ImGui:
	 *
	 *   Menu bar    GameObject > the game's objects (GameModule::DrawCreateMenu), Duplicate, Delete
	 *   Hierarchy   every object in the scene; click to select, double-click to fly the camera to it,
	 *               right-click for Duplicate / Delete
	 *   Inspector   the selected object's name, transform and components
	 *   Grass       the live grass settings, the render path and the debug views
		 *   Stats       frame times and counts
	 *   Audio       volumes per bus, mute, and where each sound comes from (a file or built in)
	 *   AI          every AI agent in the scene: its behaviour tree live (what ran, what it returned),
	 *               its blackboard and what it believes; and in 3D (F3): vision cones, beliefs vs truth
	 *   Jobs        the job system's last frame as a timeline, one row per thread
	 *
	 * In the 3D view: left-click an object to select it, drag it to move it over the ground,
	 * Delete removes it, Ctrl+D duplicates it, Tab hides the whole UI. The selected object has a gizmo
	 * (Q select only, W move, E rotate, R scale; Ctrl snaps): drag an axis handle or a ring.
	 *
	 * Play mode (the Play button, Ctrl+P): the scene is copied, the game runs on the real scene (the
	 * game spawns what it needs), and Stop (Ctrl+P, or EXIT GAME in the game's
	 * main menu) copies the saved scene back, so the edited scene is exactly as it was. The same model
	 * as Unity's Play button.
	 *
	 * While playing, the game has the mouse and keyboard (unless its menu is open): the cursor is
	 * hidden and the panels are out of the way. The game's menu (Esc in ScanPass) frees the cursor,
	 * pauses the game and brings the panels back (unless Tab has hidden them: Tab hides and shows the
	 * editor in play mode too).
	 */
	class Editor
	{
	public:
		void Initialize(const EditorContext& context);

		/** All panels. Call between ImGuiLayer::BeginFrame and ImGuiLayer::Render. */
		void Draw(float deltaSeconds);

		/**
		 * Selecting and dragging objects in the 3D view, plus the editor's hotkeys.
		 * mouseOverUi / keyboardOverUi: ImGuiLayer::WantsMouse / WantsKeyboard.
		 */
		void HandleViewportInput(bool mouseOverUi, bool keyboardOverUi);

		GameObject::Id GetSelection() const { return m_Selection; }
		void Select(GameObject::Id id) { m_Selection = id; }

		// ---- For the game's create menu (GameModule::DrawCreateMenu) ----
		Scene& GetScene() { return *m_Context.SceneToEdit; }
		/** Ground point for a new object: where the view's centre meets the pitch, nudged off other objects. */
		DirectX::XMFLOAT2 FindSpawnPoint() const;
		/** Yaw in degrees that turns an object at point to face the camera (so its front is visible). */
		float GetYawFacingCamera(const DirectX::XMFLOAT2& point) const;

		/** Puts the camera a few metres away from the object, looking at it. */
		void FocusOn(GameObject::Id id);

		/** The scene the engine starts with: a ball on the centre spot and one player from each team. */
		void CreateStartScene();

		// ---- Saving ----
		// Paths are relative to the working directory (the project folder when started from Visual Studio).
		static constexpr const char* kScenePath = "scenes/Main.scene.json";			// the scene: commit it with the code
		static constexpr const char* kAutosavePath = "scenes/Main.autosave.json";	// unsaved scene changes at exit
		static constexpr const char* kSettingsPath = "Saved/EngineSettings.json";	// per user: grass, view, camera, panels

		/** Reads the settings file. App reads it before the grass starts, because its layout sizes GPU buffers. */
		static bool ReadSettingsFile(Json& out);
		/** Applies a settings file: view options, camera, panels, grass (except the layout, fixed at start-up). */
		void ApplySettings(const Json& settings);
		Json CollectSettings() const;

		bool SaveSettings();
		bool SaveScene();
		/** File > Save, Ctrl+S: the scene and the settings. */
		void SaveAll();
		/** Loads kScenePath into the scene. False (scene untouched) if there is no such file or it is broken. */
		bool LoadScene();
		/** Reads Saved/Benchmark.json into the benchmark's plan, if the file is there. */
		void LoadBenchmarkPlan();
		/**
		 * At exit: saves the editor's own preferences (view, camera, panels, AI views) into the settings
		 * file but keeps its look settings (grass, sky, shadows, audio) as last saved with Ctrl+S; writes
		 * a modified scene to kAutosavePath (never over the real scene file).
		 */
		void OnShutdown();
		/** The settings that only Ctrl+S saves: the settings without the editor's own preferences. */
		static Json GetLookSettings(const Json& settings);
		bool IsSceneModified() const { return m_SceneModified; }

		// ---- Play mode ----
		bool IsPlaying() const { return m_Playing; }
		/**
		 * An exported game: no panels or editor keys from now on, play starts now, and when the game asks
		 * to stop (its Exit button) the program quits instead of going back to editing. False if the
		 * scene cannot be played (the reason is logged).
		 */
		bool StartExportedGame();
		bool IsExportedGame() const { return m_ExportedGame; }
		bool IsPaused() const { return m_Playing && m_Paused; }

		/** Play or stop at the start of the next frame (a safe point: no panel is walking the objects). */
		void RequestTogglePlay() { m_RequestTogglePlay = true; }
		void RequestStop() { m_RequestStop = true; }

		/**
		 * The game has the mouse and keyboard now: playing, on the HUD's Playing screen, not paused,
		 * no free camera, and the window has the focus. The App captures the mouse and passes the
		 * input to the game (core/Input) only then.
		 */
		bool IsGameInputActive() const;
		/** Play mode with the game standing still: the Pause button, or one of the game's menus open. */
		bool IsGameFrozen() const;
		/** The camera is the player's eyes (play mode without "Free camera"): the App leaves it alone. */
		bool IsGameCameraActive() const;

		/**
		 * After Scene::Update in play mode: puts the camera at the player's eye (with the scan glance)
		 * and draws the game's HUD and menus, which may start or leave the game.
		 * keyboardOverUi: ImGuiLayer::WantsKeyboard.
		 */
		void UpdateGameView(bool keyboardOverUi);

		/**
		 * Draws this frame's DebugDraw shapes over the 3D view (adding the AI debugger's own first, when
		 * F3 has it on). After the game has updated, before ImGui renders. Also while the game has the
		 * mouse, so the AI can be watched while playing.
		 */
		void DrawDebugOverlay();

	private:
		void DrawMainMenu();
		void DrawToolbarButtons();
		void DrawHierarchy();
		void DrawInspector();
		void DrawGrassPanel();
		void DrawStats(float deltaSeconds);
		void DrawAudioPanel();
		void DrawAiPanel();
		/** The AI debugger's orders: stop, or run one way (ai::DebugOrder), to test the others with. */
		void DrawAiOrders();
		void DrawJobsPanel();
		void DrawBenchmarkPanel();
		void DrawHelp();
		/** The AI debugger's 3D shapes (DebugDraw): cones, beliefs, blackboard points. */
		void AddAiDebugShapes();

		void DuplicateSelection();
		void DeleteSelection();

		void ProcessPlayRequests();
		void EnterPlay();
		void ExitPlay();
		/** Why Play cannot start (no Game Manager, empty slots), or empty. */
		std::string GetPlayProblem() const;
		void DrawPlayToolbar();
		/** The game has a first-person player to look through. */
		bool HasPlayerView() const;

		/** The scene that would be saved: the edited one, also while playing (then the copy taken at Play). */
		const Scene& GetSceneToSave() const;
		void UpdateModifiedFlag(float deltaSeconds);
		void SetStatus(const std::string& text);
		SerializationContext GetSerializationContext() const;

		/** Ray from the camera through a pixel of the window (origin and unit direction, world space). */
		void GetMouseRay(float pixelX, float pixelY, DirectX::XMVECTOR& origin, DirectX::XMVECTOR& direction) const;

		/** The nearest object the ray hits (each mesh part tested as its bounding sphere). */
		GameObject::Id PickObject(DirectX::FXMVECTOR origin, DirectX::FXMVECTOR direction) const;

		/** Where the ray meets the ground plane z = 0, if it does (in front of the camera, within 1 km). */
		static std::optional<DirectX::XMFLOAT2> IntersectGround(DirectX::FXMVECTOR origin, DirectX::FXMVECTOR direction);

		EditorContext m_Context;
		GameObject::Id m_Selection = GameObject::kInvalidId;

		// ---- Gizmo: move / rotate / scale the selection with handles ----
		enum class GizmoTool
		{
			Select,		// Q: no handles (drag the object over the ground)
			Move,		// W: an arrow per axis (world), the centre square moves over its own height
			Rotate,		// E: a ring per angle (yaw about Z, pitch, roll)
			Scale		// R: a box per local axis, the centre box all three
		};
		struct GizmoHandle
		{
			int Axis = -1;					// 0 x, 1 y, 2 z, 3 the centre (-1: none)
		};
		/** The handle under the mouse, if any (screen space). */
		GizmoHandle HitGizmo(const DirectX::XMFLOAT2& mouse) const;
		/** Drags a handle (from the press to the release), and draws the gizmo. */
		void UpdateGizmo(bool mouseOverUi);
		void DrawGizmo();
		/** The gizmo's three axes for the tool: world (move), the angles' own (rotate), local (scale). */
		void GetGizmoAxes(const Transform& transform, DirectX::XMFLOAT3 axes[3]) const;
		float GetGizmoLength(const DirectX::XMFLOAT3& at) const;
		bool ProjectToScreen(const DirectX::XMFLOAT3& point, DirectX::XMFLOAT2& out) const;
		GizmoTool m_GizmoTool = GizmoTool::Move;
		int m_GizmoAxis = -1;				// the handle being dragged (-1: none)
		int m_GizmoHover = -1;
		Transform m_GizmoStart;				// the transform when the drag started
		DirectX::XMFLOAT2 m_GizmoMouseStart = {};
		float m_GizmoParamStart = 0.f;		// move: where along the axis the drag started
		DirectX::XMFLOAT3 m_GizmoGrab = {};	// rotate: the point on the ring that was grabbed
		DirectX::XMFLOAT2 m_GizmoGroundStart = {};	// move centre: the plane point under the mouse at the start

		// Dragging an object over the ground with the left mouse button.
		bool m_DragCandidate = false;		// the button went down on the selected object
		bool m_Dragging = false;			// ... and the mouse has moved far enough to count as a drag
		DirectX::XMFLOAT2 m_DragOffset = {};	// object position minus the ground point under the mouse

		// Panel visibility (Window menu).
		bool m_ShowHierarchy = true;
		bool m_ShowInspector = true;
		bool m_ShowGrass = true;
		bool m_ShowStats = true;
		bool m_ShowAudio = false;
		bool m_ShowAi = false;
		bool m_ShowTreeEditor = false;
		TreeEditor m_TreeEditor;			// Window > Behaviour tree editor
		bool m_ShowJobs = false;
		bool m_ShowBenchmark = false;
		char m_NewShotName[64] = "My shot";
		bool m_ShowHelp = false;
		bool m_ShowDemo = false;

		// Smoothed frame time for the stats panel.
		float m_SmoothedFrameMs = 16.f;

		// Play mode.
		Scene m_EditSnapshot;				// the scene as it was when Play was pressed
		bool m_Playing = false;
		bool m_ExportedGame = false;

		// ---- File > Export game... ----
		void DrawExportDialog();
		void RunExport();
		bool m_OpenExportDialog = false;	// set by the menu; the popup opens outside the menu's ID scope
		char m_ExportName[65] = {};
		char m_ExportFolder[260] = {};
		int m_ExportCountdown = 0;			// >0: "Exporting..." is on screen, the export runs when it reaches 0
		GameExportResult m_ExportResult;
		bool m_HaveExportResult = false;
		bool m_Paused = false;
		bool m_FreeCameraInPlay = false;
		bool m_RequestTogglePlay = false;
		bool m_RequestStop = false;
		bool m_GameInputWasActive = false;
		DirectX::XMFLOAT3 m_SavedCameraPosition = {};
		float m_SavedCameraYaw = 0.f;
		float m_SavedCameraPitch = 0.f;
		float m_SavedCameraFov = 1.f;

		// AI debugger: 3D shapes on/off (F3); per tree (Opponent, Team-mate, ...): show all of them or
		// only the selected one, and which layers.
		struct AiView
		{
			bool ShowAll = true;		// every agent with this tree (off: only the selected one)
			bool Cone = true;
			bool Action = true;			// the action it is running, over its head
			bool Team = true;			// its part in the team (agent.DebugNote), and a line to its man / marker
			bool GuessMan = true;		// Debug.GuessMan: where it believes its man is
			bool GuessPlayer = false;	// Debug.GuessPlayer: where it believes the player is
			bool Going = true;			// MoveTarget, and where it will be in PredictSeconds
			float PredictSeconds = 0.5f;
			bool Marker = true;			// Debug.Marker: the opponent marking it (red: watching it)
			bool Beliefs = false;		// where it thinks the others are; the selected one also its memory
			bool Blackboard = false;	// every point on its blackboard, named (the selected one)
		};
		AiView& GetAiView(const std::string& tree);
		// Orders (DrawAiOrders): to whom, and how fast "run" is.
		enum class AiOrderTo
		{
			Selected,
			ItsTree,		// everyone with the selected one's tree (its team)
			Everyone
		};
		AiOrderTo m_AiOrderTo = AiOrderTo::Selected;
		float m_AiOrderSpeed = 300.f;	// cm/s
		std::map<std::string, AiView> m_AiViews;
		bool m_AiDraw = false;
		bool m_AiConesFullLength = true;	// every cone at its real vision range (off: only the selected one; the rest 9 m)
		// Each agent's last position and the think time it was at, for its velocity ("where it will be").
		struct AiMotion
		{
			DirectX::XMFLOAT3 Position = {};
			double Time = -1.0;
			DirectX::XMFLOAT2 Velocity = {};
		};
		std::unordered_map<uint32_t, AiMotion> m_AiMotion;

		// Saving.
		std::string m_SavedSceneText;		// the scene file's text as last saved or loaded, to notice changes
		bool m_SceneModified = false;
		std::string m_SavedSettingsText;	// the settings file's text as last loaded or saved with Ctrl+S
		bool m_SettingsModified = false;	// the look settings (grass, sky, shadows, audio) differ from it

		// ---- Undo (Ctrl+Z): the scene as it was before each of the last few changes ----
		static constexpr size_t kUndoSteps = 3;
		struct UndoStep
		{
			std::unique_ptr<Scene> State;
			GameObject::Id Selection = GameObject::kInvalidId;
		};
		/** Notices a finished change (no mouse button or widget held) and keeps the state before it. */
		void UpdateUndo(float deltaSeconds);
		void Undo();
		std::deque<UndoStep> m_UndoSteps;	// oldest first
		UndoStep m_UndoCurrent;				// the scene as it settled after the last change
		std::string m_UndoCurrentText;
		float m_UndoCheckTimer = 0.f;
		bool m_UndoRequested = false;		// from the Edit menu: done at the next input step
		float m_ModifiedCheckTimer = 0.f;
		std::string m_StatusText;
		float m_StatusTime = 0.f;
	};
}
