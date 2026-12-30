#include "editor/Editor.h"

#include "GameModule.h"
#include "ai/Agent.h"
#include "audio/AudioSystem.h"
#include "core/JobSystem.h"
#include "core/Json.h"
#include "core/Log.h"
#include "editor/Benchmark.h"
#include "editor/PerfOverlay.h"
#include "editor/ComponentInspector.h"
#include "gpu/ShaderCompiler.h"
#include "render/DebugDraw.h"
#include "core/Window.h"
#include "editor/ImGuiLayer.h"
#include "gpu/GpuProfiler.h"
#include "grass/GrassRenderer.h"
#include "render/Camera.h"
#include "render/Mesh.h"
#include "render/MeshLibrary.h"
#include "render/MeshRenderer.h"
#include "render/ObjectPass.h"
#include "render/RenderOptions.h"
#include "scene/Scene.h"
#include "scene/SceneSerializer.h"

#include "imgui.h"

#include <shellapi.h>	// ShellExecuteW: Export game > Open folder
#pragma comment(lib, "shell32.lib")

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

using namespace DirectX;

namespace ge
{
	namespace
	{
		/** A vertical field of view with so many degrees more across the screen (none: exactly the same). */
		float Widen(float verticalFov, float aspect, float degrees)
		{
			if (degrees <= 0.f || aspect <= 0.f)
			{
				return verticalFov;
			}
			const float across = 2.f * std::atan(std::tan(0.5f * verticalFov) * aspect) + XMConvertToRadians(degrees);
			return 2.f * std::atan(std::tan(0.5f * std::min(across, XMConvertToRadians(160.f))) / aspect);
		}

		/**
		 * Distance along the ray to an axis-aligned box (the slab method): the ray is inside the box where
		 * it is between both planes of all three axes at once. 0 if the ray starts inside, -1 if it misses.
		 * direction need not be unit length; the distance is in multiples of it.
		 */
		float IntersectRayBox(FXMVECTOR origin, FXMVECTOR direction, const XMFLOAT3& boxMin, const XMFLOAT3& boxMax)
		{
			XMFLOAT3 o;
			XMFLOAT3 d;
			XMStoreFloat3(&o, origin);
			XMStoreFloat3(&d, direction);
			const float originArray[3] = { o.x, o.y, o.z };
			const float directionArray[3] = { d.x, d.y, d.z };
			const float minArray[3] = { boxMin.x, boxMin.y, boxMin.z };
			const float maxArray[3] = { boxMax.x, boxMax.y, boxMax.z };

			float enter = -FLT_MAX;
			float leave = FLT_MAX;
			for (int axis = 0; axis < 3; ++axis)
			{
				if (std::fabs(directionArray[axis]) < 1e-12f)
				{
					// Parallel to these two planes: inside the slab or never.
					if (originArray[axis] < minArray[axis] || originArray[axis] > maxArray[axis])
					{
						return -1.f;
					}
					continue;
				}
				float t0 = (minArray[axis] - originArray[axis]) / directionArray[axis];
				float t1 = (maxArray[axis] - originArray[axis]) / directionArray[axis];
				if (t0 > t1)
				{
					std::swap(t0, t1);
				}
				enter = std::max(enter, t0);
				leave = std::min(leave, t1);
			}
			if (enter > leave || leave < 0.f)
			{
				return -1.f;
			}
			return std::max(enter, 0.f);
		}

		float MaxComponent(const XMFLOAT3& v)
		{
			return std::max(std::max(std::fabs(v.x), std::fabs(v.y)), std::fabs(v.z));
		}

		/** Calls visit(centre, radius) for the world-space bounding sphere of every drawable mesh part. */
		template <typename Visitor>
		void ForEachPartSphere(const GameObject& object, Visitor&& visit)
		{
			const MeshRenderer* renderer = object.GetComponent<MeshRenderer>();
			if (renderer == nullptr || !renderer->Visible)
			{
				return;
			}
			const Transform& transform = object.GetTransform();
			const XMMATRIX world = transform.GetMatrix();
			const float objectScale = MaxComponent(transform.Scale);
			for (const MeshPart& part : renderer->Parts)
			{
				if (part.Geometry == nullptr)
				{
					continue;
				}
				const XMVECTOR centre = XMVector3TransformCoord(XMLoadFloat3(&part.Offset), world);
				const float radius = part.Geometry->GetBoundingRadius() * MaxComponent(part.Scale) * objectScale;
				visit(centre, radius);
			}
		}
	}

	void Editor::Initialize(const EditorContext& context)
	{
		m_Context = context;
	}

	// ---------------------------------------------------------------------------------------------
	// Creating objects
	// ---------------------------------------------------------------------------------------------

	void Editor::CreateStartScene()
	{
		m_Context.Game->CreateStartScene(*m_Context.SceneToEdit);
		m_Selection = GameObject::kInvalidId;
	}

	float Editor::GetYawFacingCamera(const XMFLOAT2& point) const
	{
		const XMFLOAT3& cameraPosition = m_Context.ViewCamera->GetPosition();
		return XMConvertToDegrees(std::atan2(cameraPosition.y - point.y, cameraPosition.x - point.x));
	}

	XMFLOAT2 Editor::FindSpawnPoint() const
	{
		const Camera& camera = *m_Context.ViewCamera;
		const XMFLOAT3& cameraPosition = camera.GetPosition();
		const XMFLOAT2 forward = { std::cos(camera.GetYaw()), std::sin(camera.GetYaw()) };
		const XMFLOAT2 right = { -forward.y, forward.x };

		// Where the centre of the view meets the ground; 8 m ahead if that is far away or in the sky.
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		XMVECTOR origin;
		XMVECTOR direction;
		GetMouseRay(0.5f * display.x, 0.5f * display.y, origin, direction);
		std::optional<XMFLOAT2> hit = IntersectGround(origin, direction);
		XMFLOAT2 point;
		if (hit && std::hypot(hit->x - cameraPosition.x, hit->y - cameraPosition.y) < 4000.f)
		{
			point = *hit;
		}
		else
		{
			point = { cameraPosition.x + forward.x * 800.f, cameraPosition.y + forward.y * 800.f };
		}

		// Stay on (or just beside) the pitch.
		const GrassSettings& grass = m_Context.Grass->GetSettings();
		const float limitX = 0.5f * grass.FieldSizeX + 500.f;
		const float limitY = 0.5f * grass.FieldSizeY + 500.f;
		point.x = std::clamp(point.x, -limitX, limitX);
		point.y = std::clamp(point.y, -limitY, limitY);

		// Step sideways until no other object stands there, so repeated clicks do not stack objects.
		for (int attempt = 0; attempt < 16; ++attempt)
		{
			bool blocked = false;
			for (const std::unique_ptr<GameObject>& object : m_Context.SceneToEdit->GetObjects())
			{
				const XMFLOAT3& p = object->GetTransform().Position;
				if (std::hypot(p.x - point.x, p.y - point.y) < 80.f)
				{
					blocked = true;
					break;
				}
			}
			if (!blocked)
			{
				break;
			}
			point.x += right.x * 90.f;
			point.y += right.y * 90.f;
		}
		return point;
	}

	// ---------------------------------------------------------------------------------------------
	// Saving
	// ---------------------------------------------------------------------------------------------

	SerializationContext Editor::GetSerializationContext() const
	{
		SerializationContext context;
		context.Meshes = m_Context.Meshes;
		return context;
	}

	const Scene& Editor::GetSceneToSave() const
	{
		return m_Playing ? m_EditSnapshot : *m_Context.SceneToEdit;
	}

	void Editor::SetStatus(const std::string& text)
	{
		m_StatusText = text;
		m_StatusTime = 4.f;
		GE_LOG("%s", text.c_str());
	}

	bool Editor::ReadSettingsFile(Json& out)
	{
		std::string error;
		if (!LoadJsonFile(kSettingsPath, out, error))
		{
			if (std::filesystem::exists(kSettingsPath))
			{
				GE_LOG("Settings not loaded: %s", error.c_str());
			}
			return false;
		}
		return true;
	}

	Json Editor::CollectSettings() const
	{
		Json root = Json::object();
		root["version"] = 1;

		const RenderOptions& options = *m_Context.Options;
		Json view = Json::object();
		view["vsync"] = options.VSync;
		view["debugMode"] = options.DebugMode;
		view["showUi"] = options.ShowUi;
		view["perfOverlay"] = options.ShowPerfOverlay;
		view["perfOverlayCorner"] = options.PerfOverlayCorner;
		view["perfOverlayScale"] = options.PerfOverlayScale;
		root["view"] = std::move(view);

		const SkySettings& sky = options.Sky;
		Json skyJson = Json::object();
		skyJson["sunElevation"] = sky.SunElevation;
		skyJson["sunAzimuth"] = sky.SunAzimuth;
		skyJson["sunAhead"] = sky.SunAhead;
		skyJson["sunAheadSide"] = sky.SunAheadSide;
		skyJson["sunAheadElevation"] = sky.SunAheadElevation;
		skyJson["zenithColor"] = MakeVector(sky.ZenithColor[0], sky.ZenithColor[1], sky.ZenithColor[2]);
		skyJson["horizonColor"] = MakeVector(sky.HorizonColor[0], sky.HorizonColor[1], sky.HorizonColor[2]);
		skyJson["sunDiscRadius"] = sky.SunDiscRadius;
		skyJson["sunDiscBrightness"] = sky.SunDiscBrightness;
		root["sky"] = std::move(skyJson);

		const ShadowSettings& shadows = options.Shadows;
		Json shadowJson = Json::object();
		shadowJson["enabled"] = shadows.Enabled;
		shadowJson["objectsCast"] = shadows.ObjectsCast;
		shadowJson["sceneryCast"] = shadows.SceneryCast;
		shadowJson["grassCasts"] = shadows.GrassCasts;
		shadowJson["grassCascades"] = shadows.GrassCascades;
		shadowJson["grassShadowFade"] = shadows.GrassShadowFade;
		shadowJson["cascades"] = shadows.CascadeCount;
		shadowJson["resolution"] = shadows.Resolution;
		shadowJson["distance"] = shadows.Distance;
		shadowJson["fade"] = shadows.FadeFraction;
		shadowJson["splitBlend"] = shadows.SplitBlend;
		shadowJson["softness"] = shadows.Softness;
		shadowJson["normalBias"] = shadows.NormalBias;
		root["shadows"] = std::move(shadowJson);

		// The editor camera (while playing, the one saved at Play: the game moves the camera).
		const Camera& camera = *m_Context.ViewCamera;
		const XMFLOAT3 position = m_Playing ? m_SavedCameraPosition : camera.GetPosition();
		Json cameraJson = Json::object();
		cameraJson["position"] = MakeVector(position.x, position.y, position.z);
		cameraJson["yaw"] = m_Playing ? m_SavedCameraYaw : camera.GetYaw();
		cameraJson["pitch"] = m_Playing ? m_SavedCameraPitch : camera.GetPitch();
		root["camera"] = std::move(cameraJson);

		Json panels = Json::object();
		panels["hierarchy"] = m_ShowHierarchy;
		panels["inspector"] = m_ShowInspector;
		panels["grass"] = m_ShowGrass;
		panels["stats"] = m_ShowStats;
		panels["audio"] = m_ShowAudio;
		panels["ai"] = m_ShowAi;
		panels["treeEditor"] = m_ShowTreeEditor;
		panels["jobs"] = m_ShowJobs;
		panels["benchmark"] = m_ShowBenchmark;
		panels["aiDraw"] = m_AiDraw;
		root["panels"] = std::move(panels);

		Json aiViews = Json::object();
		for (const auto& [tree, view] : m_AiViews)
		{
			Json v = Json::object();
			v["showAll"] = view.ShowAll;
			v["cone"] = view.Cone;
			v["action"] = view.Action;
			v["team"] = view.Team;
			v["guessMan"] = view.GuessMan;
			v["guessPlayer"] = view.GuessPlayer;
			v["going"] = view.Going;
			v["predictSeconds"] = view.PredictSeconds;
			v["marker"] = view.Marker;
			v["beliefs"] = view.Beliefs;
			v["blackboard"] = view.Blackboard;
			aiViews[tree] = std::move(v);
		}
		root["aiViews"] = std::move(aiViews);
		root["aiConesFullLength"] = m_AiConesFullLength;

		if (const AudioSystem* audio = m_Context.Audio)
		{
			Json audioJson = Json::object();
			audioJson["master"] = audio->MasterVolume;
			audioJson["effects"] = audio->BusVolume[(size_t)SoundBus::Effects];
			audioJson["ambience"] = audio->BusVolume[(size_t)SoundBus::Ambience];
			audioJson["ui"] = audio->BusVolume[(size_t)SoundBus::Ui];
			audioJson["muted"] = audio->Muted;
			root["audio"] = std::move(audioJson);
		}

		const GrassRenderer& grass = *m_Context.Grass;
		Json grassJson = Json::object();
		grass.GetSettings().Save(grassJson);
		root["grass"] = std::move(grassJson);
		root["grassEnabled"] = grass.IsEnabled();
		root["grassPath"] = grass.GetPath() == GrassRenderer::Path::MeshShader ? "MeshShader" : "Compute";
		return root;
	}

	void Editor::ApplySettings(const Json& settings)
	{
		m_SavedSettingsText = WriteJson(settings);
		m_SettingsModified = false;
		RenderOptions& options = *m_Context.Options;
		const Json& view = JsonGet(settings, "view");
		ReadField(view, "vsync", options.VSync);
		ReadField(view, "debugMode", options.DebugMode);
		options.DebugMode = std::min(options.DebugMode, (uint32_t)DEBUG_MODE_COUNT - 1);
		ReadField(view, "showUi", options.ShowUi);
		ReadField(view, "perfOverlay", options.ShowPerfOverlay);
		ReadField(view, "perfOverlayCorner", options.PerfOverlayCorner);
		ReadField(view, "perfOverlayScale", options.PerfOverlayScale);
		options.PerfOverlayCorner = std::clamp(options.PerfOverlayCorner, 0, 3);
		options.PerfOverlayScale = std::clamp(options.PerfOverlayScale, 0.75f, 2.5f);

		SkySettings& sky = options.Sky;
		const Json& skyJson = JsonGet(settings, "sky");
		ReadField(skyJson, "sunElevation", sky.SunElevation);
		ReadField(skyJson, "sunAzimuth", sky.SunAzimuth);
		ReadField(skyJson, "sunAhead", sky.SunAhead);
		ReadField(skyJson, "sunAheadSide", sky.SunAheadSide);
		ReadField(skyJson, "sunAheadElevation", sky.SunAheadElevation);
		ReadVector(JsonGet(skyJson, "zenithColor"), sky.ZenithColor, 3);
		ReadVector(JsonGet(skyJson, "horizonColor"), sky.HorizonColor, 3);
		ReadField(skyJson, "sunDiscRadius", sky.SunDiscRadius);
		ReadField(skyJson, "sunDiscBrightness", sky.SunDiscBrightness);

		ShadowSettings& shadows = options.Shadows;
		const Json& shadowJson = JsonGet(settings, "shadows");
		ReadField(shadowJson, "enabled", shadows.Enabled);
		ReadField(shadowJson, "objectsCast", shadows.ObjectsCast);
		ReadField(shadowJson, "sceneryCast", shadows.SceneryCast);
		ReadField(shadowJson, "grassCasts", shadows.GrassCasts);
		ReadField(shadowJson, "grassCascades", shadows.GrassCascades);
		ReadField(shadowJson, "grassShadowFade", shadows.GrassShadowFade);
		ReadField(shadowJson, "cascades", shadows.CascadeCount);
		ReadField(shadowJson, "resolution", shadows.Resolution);
		ReadField(shadowJson, "distance", shadows.Distance);
		ReadField(shadowJson, "fade", shadows.FadeFraction);
		ReadField(shadowJson, "splitBlend", shadows.SplitBlend);
		ReadField(shadowJson, "softness", shadows.Softness);
		ReadField(shadowJson, "normalBias", shadows.NormalBias);
		shadows.Validate();

		const Json& cameraJson = JsonGet(settings, "camera");
		if (cameraJson.is_object())
		{
			Camera& camera = *m_Context.ViewCamera;
			XMFLOAT3 position = camera.GetPosition();
			ReadVector(JsonGet(cameraJson, "position"), &position.x, 3);
			camera.SetPosition(position);
			camera.SetRotation(JsonFloat(JsonGet(cameraJson, "yaw"), camera.GetYaw()), JsonFloat(JsonGet(cameraJson, "pitch"), camera.GetPitch()));
		}

		const Json& panels = JsonGet(settings, "panels");
		ReadField(panels, "hierarchy", m_ShowHierarchy);
		ReadField(panels, "inspector", m_ShowInspector);
		ReadField(panels, "grass", m_ShowGrass);
		ReadField(panels, "stats", m_ShowStats);
		ReadField(panels, "audio", m_ShowAudio);
		ReadField(panels, "ai", m_ShowAi);
		ReadField(panels, "treeEditor", m_ShowTreeEditor);
		ReadField(panels, "jobs", m_ShowJobs);
		ReadField(panels, "benchmark", m_ShowBenchmark);
		ReadField(panels, "aiDraw", m_AiDraw);
		ReadField(settings, "aiConesFullLength", m_AiConesFullLength);
		const Json& aiViews = JsonGet(settings, "aiViews");
		if (aiViews.is_object())
		{
			for (auto it = aiViews.begin(); it != aiViews.end(); ++it)
			{
				AiView& view = GetAiView(it.key());
				const Json& v = it.value();
				ReadField(v, "showAll", view.ShowAll);
				ReadField(v, "cone", view.Cone);
				ReadField(v, "action", view.Action);
				ReadField(v, "team", view.Team);
				ReadField(v, "guessMan", view.GuessMan);
				ReadField(v, "guessPlayer", view.GuessPlayer);
				ReadField(v, "going", view.Going);
				ReadField(v, "predictSeconds", view.PredictSeconds);
				ReadField(v, "marker", view.Marker);
				ReadField(v, "beliefs", view.Beliefs);
				ReadField(v, "blackboard", view.Blackboard);
			}
		}

		if (AudioSystem* audio = m_Context.Audio)
		{
			const Json& audioJson = JsonGet(settings, "audio");
			ReadField(audioJson, "master", audio->MasterVolume);
			ReadField(audioJson, "effects", audio->BusVolume[(size_t)SoundBus::Effects]);
			ReadField(audioJson, "ambience", audio->BusVolume[(size_t)SoundBus::Ambience]);
			ReadField(audioJson, "ui", audio->BusVolume[(size_t)SoundBus::Ui]);
			ReadField(audioJson, "muted", audio->Muted);
			audio->MasterVolume = std::clamp(audio->MasterVolume, 0.f, 1.f);
			for (float& volume : audio->BusVolume)
			{
				volume = std::clamp(volume, 0.f, 1.f);
			}
		}

		// Grass: everything but the layout, which sized the GPU buffers at start-up and must not change now.
		GrassRenderer& grass = *m_Context.Grass;
		GrassSettings& grassSettings = grass.EditSettings();
		const GrassSettings layout = grassSettings;
		grassSettings.Load(JsonGet(settings, "grass"));
		grassSettings.FieldSizeX = layout.FieldSizeX;
		grassSettings.FieldSizeY = layout.FieldSizeY;
		grassSettings.TileSize = layout.TileSize;
		grassSettings.BladesPerTileSide = layout.BladesPerTileSide;
		grassSettings.MaxBladesNear = layout.MaxBladesNear;
		grassSettings.MaxBladesFar = layout.MaxBladesFar;

		bool grassEnabled = grass.IsEnabled();
		ReadField(settings, "grassEnabled", grassEnabled);
		grass.SetEnabled(grassEnabled);
		std::string path;
		ReadField(settings, "grassPath", path);
		if (!path.empty())
		{
			grass.SetPath(path == "MeshShader" ? GrassRenderer::Path::MeshShader : GrassRenderer::Path::Compute);
		}
	}

	bool Editor::SaveSettings()
	{
		const Json settings = CollectSettings();
		if (!SaveJsonFile(kSettingsPath, settings))
		{
			return false;
		}
		m_SavedSettingsText = WriteJson(settings);
		m_SettingsModified = false;
		return true;
	}

	Json Editor::GetLookSettings(const Json& settings)
	{
		Json look = settings.is_object() ? settings : Json::object();
		for (const char* key : { "version", "view", "camera", "panels", "aiViews", "aiConesFullLength" })
		{
			look.erase(key);
		}
		return look;
	}

	bool Editor::SaveScene()
	{
		const Json json = SceneSerializer::Save(GetSceneToSave(), GetSerializationContext());
		if (!SaveJsonFile(kScenePath, json))
		{
			return false;
		}
		m_SavedSceneText = WriteJson(json);
		m_SceneModified = false;
		return true;
	}

	void Editor::SaveAll()
	{
		const bool scene = SaveScene();
		const bool settings = SaveSettings();
		if (scene && settings)
		{
			SetStatus(std::string("Saved ") + kScenePath + " and " + kSettingsPath);
		}
		else
		{
			SetStatus(std::string("Save FAILED: ") + (scene ? kSettingsPath : kScenePath));
		}
	}

	bool Editor::LoadScene()
	{
		Json json;
		std::string error;
		if (!LoadJsonFile(kScenePath, json, error))
		{
			if (std::filesystem::exists(kScenePath))
			{
				GE_LOG("Scene not loaded: %s", error.c_str());
			}
			return false;
		}
		if (!SceneSerializer::Load(json, *m_Context.SceneToEdit, GetSerializationContext(), error))
		{
			GE_LOG("Scene not loaded: %s", error.c_str());
			return false;
		}
		// Compare against the scene as this engine writes it, so loading alone never counts as a change.
		m_SavedSceneText = WriteJson(SceneSerializer::Save(*m_Context.SceneToEdit, GetSerializationContext()));
		m_SceneModified = false;
		GE_LOG("Loaded %s (%zu objects)", kScenePath, m_Context.SceneToEdit->GetObjects().size());

		// The game brings old objects up to date. After the saved text was taken, so the scene shows as
		// changed and the upgrade is kept at the next save.
		m_Context.Game->UpgradeLoadedScene(*m_Context.SceneToEdit);
		return true;
	}

	void Editor::UpdateModifiedFlag(float deltaSeconds)
	{
		// Writing the scene to text takes well under a millisecond for a scene this size; twice a second is plenty.
		m_ModifiedCheckTimer -= deltaSeconds;
		if (m_ModifiedCheckTimer > 0.f)
		{
			return;
		}
		m_ModifiedCheckTimer = 0.5f;
		m_SceneModified = WriteJson(SceneSerializer::Save(GetSceneToSave(), GetSerializationContext())) != m_SavedSceneText;

		Json saved;
		std::string error;
		const bool haveSaved = !m_SavedSettingsText.empty() && ParseJson(m_SavedSettingsText, saved, error);
		m_SettingsModified = haveSaved && WriteJson(GetLookSettings(CollectSettings())) != WriteJson(GetLookSettings(saved));
	}

	// ---------------------------------------------------------------------------------------------
	// Undo
	// ---------------------------------------------------------------------------------------------

	void Editor::UpdateUndo(float deltaSeconds)
	{
		if (m_Playing)
		{
			m_UndoCurrentText.clear();	// play changes are not edits: start again from the scene after Stop
			return;
		}
		// Only between changes: a drag, a slider or a text field still held is one change in the making.
		if (ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left) || m_GizmoAxis >= 0 || m_Dragging)
		{
			return;
		}
		m_UndoCheckTimer -= deltaSeconds;
		if (m_UndoCheckTimer > 0.f && !m_UndoCurrentText.empty())
		{
			return;
		}
		m_UndoCheckTimer = 0.25f;

		const Scene& scene = *m_Context.SceneToEdit;
		std::string text = WriteJson(SceneSerializer::Save(scene, GetSerializationContext()));
		if (text == m_UndoCurrentText)
		{
			return;
		}
		if (!m_UndoCurrentText.empty() && m_UndoCurrent.State)
		{
			// A change happened since the scene last settled: what it was before is one undo step.
			m_UndoSteps.push_back(std::move(m_UndoCurrent));
			while (m_UndoSteps.size() > kUndoSteps)
			{
				m_UndoSteps.pop_front();
			}
		}
		m_UndoCurrent.State = std::make_unique<Scene>();
		m_UndoCurrent.State->CopyFrom(scene);
		m_UndoCurrent.Selection = m_Selection;
		m_UndoCurrentText = std::move(text);
	}

	void Editor::Undo()
	{
		if (m_UndoSteps.empty())
		{
			SetStatus("Nothing to undo");
			return;
		}
		UndoStep step = std::move(m_UndoSteps.back());
		m_UndoSteps.pop_back();
		Scene& scene = *m_Context.SceneToEdit;
		scene.CopyFrom(*step.State);
		m_Selection = scene.Find(step.Selection) != nullptr ? step.Selection : GameObject::kInvalidId;
		m_GizmoAxis = -1;
		m_DragCandidate = false;
		m_Dragging = false;

		// The restored scene is the settled one now, so the undo itself is not taken as a new change.
		m_UndoCurrent = std::move(step);
		m_UndoCurrentText = WriteJson(SceneSerializer::Save(scene, GetSerializationContext()));
		m_UndoCheckTimer = 0.25f;
		m_ModifiedCheckTimer = 0.f;
		SetStatus("Undo (" + std::to_string(m_UndoSteps.size()) + " more)");
	}

	void Editor::OnShutdown()
	{
		if (m_Context.SceneToEdit == nullptr || m_Context.Grass == nullptr || m_ExportedGame)
		{
			return;	// start-up failed before the editor was set up, or a player's game: nothing to save
		}
		// The editor's preferences are kept; the look settings only as last saved with Ctrl+S (or, with no
		// settings file yet, as they are now).
		Json saved;
		std::string error;
		Json settings = CollectSettings();
		if (!m_SavedSettingsText.empty() && ParseJson(m_SavedSettingsText, saved, error) && saved.is_object())
		{
			Json look = GetLookSettings(saved);
			for (auto it = look.begin(); it != look.end(); ++it)
			{
				settings[it.key()] = it.value();
			}
		}
		SaveJsonFile(kSettingsPath, settings);
		m_ModifiedCheckTimer = 0.f;
		UpdateModifiedFlag(0.f);
		if (m_SceneModified)
		{
			const Json json = SceneSerializer::Save(GetSceneToSave(), GetSerializationContext());
			if (SaveJsonFile(kAutosavePath, json))
			{
				GE_LOG("The scene had unsaved changes: kept in %s (rename it to %s to use it)", kAutosavePath, kScenePath);
			}
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Play mode
	// ---------------------------------------------------------------------------------------------

	std::string Editor::GetPlayProblem() const
	{
		return m_Context.Game->GetPlayProblem(*m_Context.SceneToEdit);
	}

	bool Editor::StartExportedGame()
	{
		m_ExportedGame = true;
		EnterPlay();
		return m_Playing;
	}

	void Editor::ProcessPlayRequests()
	{
		if (m_ExportedGame)
		{
			// The game's Exit leaves the program: there is no editor to go back to.
			if (m_RequestStop || m_RequestTogglePlay)
			{
				PostQuitMessage(0);
			}
			m_RequestStop = false;
			m_RequestTogglePlay = false;
			return;
		}
		if (m_RequestStop && m_Playing)
		{
			ExitPlay();
		}
		else if (m_RequestTogglePlay)
		{
			if (m_Playing)
			{
				ExitPlay();
			}
			else
			{
				EnterPlay();
			}
		}
		m_RequestStop = false;
		m_RequestTogglePlay = false;
	}

	void Editor::EnterPlay()
	{
		const std::string problem = GetPlayProblem();
		if (!problem.empty())
		{
			GE_LOG("Cannot play: %s", problem.c_str());
			return;
		}

		Scene& scene = *m_Context.SceneToEdit;
		Camera& camera = *m_Context.ViewCamera;

		// Everything that play mode may change, saved so Stop can put it back.
		m_EditSnapshot.CopyFrom(scene);
		m_SavedCameraPosition = camera.GetPosition();
		m_SavedCameraYaw = camera.GetYaw();
		m_SavedCameraPitch = camera.GetPitch();
		m_SavedCameraFov = camera.GetVerticalFov();

		m_Playing = true;
		m_Paused = false;
		m_DragCandidate = false;
		m_Dragging = false;

		GE_LOG("Play");
		scene.BeginPlay();
		m_Context.Game->OnPlayStarted(scene);
		m_GameInputWasActive = false;
	}

	void Editor::ExitPlay()
	{
		Scene& scene = *m_Context.SceneToEdit;
		scene.EndPlay();
		scene.CopyFrom(m_EditSnapshot);	// every spawned or changed object goes; the edited scene comes back
		m_EditSnapshot.Clear();

		Camera& camera = *m_Context.ViewCamera;
		camera.SetPosition(m_SavedCameraPosition);
		camera.SetRotation(m_SavedCameraYaw, m_SavedCameraPitch);
		camera.SetVerticalFov(m_SavedCameraFov);

		m_Playing = false;
		m_Paused = false;
		m_GameInputWasActive = false;
		m_Context.Game->OnPlayStopped();
		if (m_Context.AppWindow != nullptr)
		{
			m_Context.AppWindow->SetMouseCaptured(false);
		}
		if (scene.Find(m_Selection) == nullptr)
		{
			m_Selection = GameObject::kInvalidId;
		}
		GE_LOG("Stop: scene restored");
	}

	bool Editor::HasPlayerView() const
	{
		PlayerView view;
		return m_Context.Game->GetPlayerView(*m_Context.SceneToEdit, view);
	}

	bool Editor::IsGameInputActive() const
	{
		if (!m_Playing || m_Paused || m_FreeCameraInPlay || m_Context.Game->IsMenuOpen() || !HasPlayerView())
		{
			return false;
		}
		// Not while another program has the focus: the cursor must be free to use it.
		return m_Context.AppWindow != nullptr && GetForegroundWindow() == m_Context.AppWindow->GetHandle();
	}

	bool Editor::IsGameFrozen() const
	{
		return m_Playing && (m_Paused || m_Context.Game->IsMenuOpen());
	}

	bool Editor::IsGameCameraActive() const
	{
		return m_Playing && !m_FreeCameraInPlay && HasPlayerView();
	}

	void Editor::UpdateGameView(bool keyboardOverUi)
	{
		if (!m_Playing)
		{
			return;
		}
		Scene& scene = *m_Context.SceneToEdit;

		// First person: the camera where the game says the player's eyes are. The game is told which
		// camera it is (the player's body has no head while the camera is in it).
		m_Context.Game->SetPlayerViewInUse(scene, !m_FreeCameraInPlay);
		Camera& camera = *m_Context.ViewCamera;
		PlayerView view;
		if (!m_FreeCameraInPlay && m_Context.Game->GetPlayerView(scene, view))
		{
			camera.SetPosition(view.Eye);
			camera.SetRotation(view.Yaw, view.Pitch);
			camera.SetVerticalFov(Widen(m_SavedCameraFov, camera.GetAspectRatio(), view.Wider));
		}
		else if (m_FreeCameraInPlay)
		{
			camera.SetVerticalFov(m_SavedCameraFov);
		}

		if (m_Context.Game->DrawPlayUi(scene, camera, !keyboardOverUi, m_Paused))
		{
			RequestStop();
		}

		// Coming back to the game (a menu closed, the window got the focus back).
		const bool active = IsGameInputActive();
		if (active && !m_GameInputWasActive)
		{
			m_Context.Game->OnGameInputResumed(scene);
		}
		m_GameInputWasActive = active;
	}

	void Editor::DrawPlayToolbar()
	{
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 0.5f * viewport->WorkSize.x, viewport->WorkPos.y + 6.f), ImGuiCond_Always, ImVec2(0.5f, 0.f));
		ImGui::SetNextWindowBgAlpha(0.85f);
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove
			| ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
		if (ImGui::Begin("##PlayToolbar", nullptr, flags))
		{
			if (!m_Playing)
			{
				const std::string problem = GetPlayProblem();
				ImGui::BeginDisabled(!problem.empty());
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.48f, 0.22f, 1.f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.62f, 0.29f, 1.f));
				if (ImGui::Button("  Play  "))
				{
					RequestTogglePlay();
				}
				ImGui::PopStyleColor(2);
				ImGui::EndDisabled();
				ImGui::SameLine();
				if (problem.empty())
				{
					ImGui::TextDisabled("Ctrl+P");
				}
				else
				{
					ImGui::TextColored(ImVec4(1.f, 0.45f, 0.3f, 1.f), "%s", problem.c_str());
				}
				// The gizmo's tool.
				const char* tools[] = { "Q Select", "W Move", "E Rotate", "R Scale" };
				for (int tool = 0; tool < 4; ++tool)
				{
					ImGui::SameLine(0.f, tool == 0 ? 18.f : 4.f);
					const bool current = (int)m_GizmoTool == tool;
					if (current)
					{
						ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
					}
					if (ImGui::Button(tools[tool]))
					{
						m_GizmoTool = (GizmoTool)tool;
					}
					if (current)
					{
						ImGui::PopStyleColor();
					}
				}
				ImGui::SetItemTooltip("Drag a handle of the selected object. Ctrl snaps: 10 cm, 15 degrees, 0.1.");
			}
			else
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.16f, 0.14f, 1.f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.22f, 0.18f, 1.f));
				if (ImGui::Button("  Stop  "))
				{
					RequestStop();
				}
				ImGui::PopStyleColor(2);
				ImGui::SameLine();
				if (ImGui::Button(m_Paused ? "Resume" : "Pause"))
				{
					m_Paused = !m_Paused;
				}
				ImGui::SameLine();
				ImGui::Checkbox("Free camera", &m_FreeCameraInPlay);
				ImGui::SetItemTooltip("Off: first person, as the player. On: fly with the right mouse button and WASD.");
				ImGui::SameLine();
				ImGui::TextDisabled("Ctrl+P: stop");
			}
		}
		ImGui::End();
	}

	void Editor::DuplicateSelection()
	{
		if (GameObject* copy = m_Context.SceneToEdit->Duplicate(m_Selection))
		{
			// Beside the original rather than inside it.
			copy->GetTransform().Position.y += 90.f;
			m_Selection = copy->GetId();
		}
	}

	void Editor::DeleteSelection()
	{
		m_Context.SceneToEdit->Destroy(m_Selection);
		m_Selection = GameObject::kInvalidId;
	}

	void Editor::FocusOn(GameObject::Id id)
	{
		const GameObject* object = m_Context.SceneToEdit->Find(id);
		if (object == nullptr)
		{
			return;
		}

		// A sphere around all the object's parts: average the centres, then grow to cover every part.
		XMVECTOR centre = XMVectorZero();
		int parts = 0;
		ForEachPartSphere(*object, [&](FXMVECTOR partCentre, float) { centre = XMVectorAdd(centre, partCentre); ++parts; });
		float radius = 50.f;
		if (parts > 0)
		{
			centre = XMVectorScale(centre, 1.f / (float)parts);
			ForEachPartSphere(*object, [&](FXMVECTOR partCentre, float partRadius)
			{
				radius = std::max(radius, XMVectorGetX(XMVector3Length(XMVectorSubtract(partCentre, centre))) + partRadius);
			});
		}
		else
		{
			centre = XMLoadFloat3(&object->GetTransform().Position);
		}

		// Keep the camera's heading, look slightly down, back off until the object fills the view.
		Camera& camera = *m_Context.ViewCamera;
		const float yaw = camera.GetYaw();
		const float pitch = XMConvertToRadians(-18.f);
		const XMVECTOR forward = XMVectorSet(std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch), 0.f);
		const float distance = std::max(radius * 3.5f, 120.f);

		XMFLOAT3 position;
		XMStoreFloat3(&position, XMVectorSubtract(centre, XMVectorScale(forward, distance)));
		position.z = std::max(position.z, 15.f);
		camera.SetPosition(position);
		camera.SetRotation(yaw, pitch);
	}

	// ---------------------------------------------------------------------------------------------
	// The 3D view: picking and dragging
	// ---------------------------------------------------------------------------------------------

	void Editor::GetMouseRay(float pixelX, float pixelY, XMVECTOR& origin, XMVECTOR& direction) const
	{
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		const float ndcX = 2.f * pixelX / std::max(display.x, 1.f) - 1.f;
		const float ndcY = 1.f - 2.f * pixelY / std::max(display.y, 1.f);

		// Undo the view-projection: a point on the near plane (depth 1 with reversed Z) and one further
		// in (depth 0.5) give the ray through that pixel.
		const XMMATRIX inverseViewProjection = XMMatrixInverse(nullptr, m_Context.ViewCamera->GetViewProjection());
		const XMVECTOR nearPoint = XMVector3TransformCoord(XMVectorSet(ndcX, ndcY, 1.f, 1.f), inverseViewProjection);
		const XMVECTOR farPoint = XMVector3TransformCoord(XMVectorSet(ndcX, ndcY, 0.5f, 1.f), inverseViewProjection);
		origin = nearPoint;
		direction = XMVector3Normalize(XMVectorSubtract(farPoint, nearPoint));
	}

	// ---------------------------------------------------------------------------------------------
	// Gizmo
	// ---------------------------------------------------------------------------------------------

	namespace
	{
		constexpr float kGizmoPickPixels = 8.f;
		constexpr int kRingSegments = 64;

		const ImU32 kGizmoColors[4] = { IM_COL32(232, 72, 72, 255), IM_COL32(86, 204, 86, 255), IM_COL32(84, 128, 245, 255), IM_COL32(230, 230, 230, 255) };
		const ImU32 kGizmoActive = IM_COL32(255, 220, 60, 255);

		float DistanceToSegment(const XMFLOAT2& p, const XMFLOAT2& a, const XMFLOAT2& b)
		{
			const float abx = b.x - a.x;
			const float aby = b.y - a.y;
			const float length2 = abx * abx + aby * aby;
			const float t = length2 > 1e-6f ? std::clamp(((p.x - a.x) * abx + (p.y - a.y) * aby) / length2, 0.f, 1.f) : 0.f;
			return std::hypot(p.x - (a.x + abx * t), p.y - (a.y + aby * t));
		}

		XMFLOAT3 Add(const XMFLOAT3& a, const XMFLOAT3& b, float scale = 1.f)
		{
			return { a.x + b.x * scale, a.y + b.y * scale, a.z + b.z * scale };
		}

		/** Two unit vectors at right angles to the axis and each other: the plane of its ring. */
		void RingBasis(const XMFLOAT3& axis, XMFLOAT3& u, XMFLOAT3& v)
		{
			const XMVECTOR a = XMVector3Normalize(XMLoadFloat3(&axis));
			const XMVECTOR helper = std::fabs(axis.z) < 0.9f ? XMVectorSet(0.f, 0.f, 1.f, 0.f) : XMVectorSet(1.f, 0.f, 0.f, 0.f);
			const XMVECTOR first = XMVector3Normalize(XMVector3Cross(a, helper));
			XMStoreFloat3(&u, first);
			XMStoreFloat3(&v, XMVector3Cross(a, first));
		}

		XMFLOAT3 RingPoint(const XMFLOAT3& center, const XMFLOAT3& u, const XMFLOAT3& v, float radius, int i)
		{
			const float angle = XM_2PI * (float)i / (float)kRingSegments;
			return Add(Add(center, u, radius * std::cos(angle)), v, radius * std::sin(angle));
		}

		/** Along a line (point, unit direction): where it comes closest to a ray. */
		float ClosestOnLine(const XMFLOAT3& point, const XMFLOAT3& axis, FXMVECTOR origin, FXMVECTOR direction)
		{
			const XMVECTOR a = XMLoadFloat3(&axis);
			const XMVECTOR w = XMVectorSubtract(XMLoadFloat3(&point), origin);
			const float b = XMVectorGetX(XMVector3Dot(a, direction));
			const float c1 = XMVectorGetX(XMVector3Dot(a, w));
			const float c2 = XMVectorGetX(XMVector3Dot(direction, w));
			const float denominator = 1.f - b * b;
			return denominator > 1e-5f ? (b * c2 - c1) / denominator : 0.f;
		}

		float Snap(float value, float step)
		{
			return std::round(value / step) * step;
		}
	}

	bool Editor::ProjectToScreen(const XMFLOAT3& point, XMFLOAT2& out) const
	{
		const XMVECTOR clip = XMVector4Transform(XMVectorSet(point.x, point.y, point.z, 1.f), m_Context.ViewCamera->GetViewProjection());
		const float w = XMVectorGetW(clip);
		if (w <= 1e-3f)
		{
			return false;	// behind the camera
		}
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		out = { (XMVectorGetX(clip) / w * 0.5f + 0.5f) * display.x, (0.5f - XMVectorGetY(clip) / w * 0.5f) * display.y };
		return true;
	}

	float Editor::GetGizmoLength(const XMFLOAT3& at) const
	{
		// About the same size on screen however far away: a fixed share of the distance.
		const XMFLOAT3& eye = m_Context.ViewCamera->GetPosition();
		return std::max(std::sqrt((at.x - eye.x) * (at.x - eye.x) + (at.y - eye.y) * (at.y - eye.y) + (at.z - eye.z) * (at.z - eye.z)) * 0.16f, 1.f);
	}

	void Editor::GetGizmoAxes(const Transform& transform, XMFLOAT3 axes[3]) const
	{
		if (m_GizmoTool == GizmoTool::Move)
		{
			axes[0] = { 1.f, 0.f, 0.f };
			axes[1] = { 0.f, 1.f, 0.f };
			axes[2] = { 0.f, 0.f, 1.f };
			return;
		}
		const XMMATRIX rotation = transform.GetRotationMatrix();
		XMStoreFloat3(&axes[0], XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(1.f, 0.f, 0.f, 0.f), rotation)));
		if (m_GizmoTool == GizmoTool::Rotate)
		{
			// The angles' own axes: roll about the object's X, pitch about Y turned by the yaw, yaw about Z.
			const float yaw = XMConvertToRadians(transform.Yaw);
			axes[1] = { -std::sin(yaw), std::cos(yaw), 0.f };
			axes[2] = { 0.f, 0.f, 1.f };
			return;
		}
		XMStoreFloat3(&axes[1], XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.f, 1.f, 0.f, 0.f), rotation)));
		XMStoreFloat3(&axes[2], XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.f, 0.f, 1.f, 0.f), rotation)));
	}

	Editor::GizmoHandle Editor::HitGizmo(const XMFLOAT2& mouse) const
	{
		GizmoHandle hit;
		const GameObject* object = m_Context.SceneToEdit->Find(m_Selection);
		XMFLOAT2 center;
		if (object == nullptr || m_GizmoTool == GizmoTool::Select || !ProjectToScreen(object->GetTransform().Position, center))
		{
			return hit;
		}
		const Transform& transform = object->GetTransform();
		const float length = GetGizmoLength(transform.Position);
		XMFLOAT3 axes[3];
		GetGizmoAxes(transform, axes);
		float best = kGizmoPickPixels;
		if (m_GizmoTool != GizmoTool::Rotate && std::hypot(mouse.x - center.x, mouse.y - center.y) < kGizmoPickPixels + 2.f)
		{
			hit.Axis = 3;
			return hit;
		}
		for (int axis = 0; axis < 3; ++axis)
		{
			if (m_GizmoTool == GizmoTool::Rotate)
			{
				XMFLOAT3 u;
				XMFLOAT3 v;
				RingBasis(axes[axis], u, v);
				XMFLOAT2 previous;
				bool hasPrevious = false;
				for (int i = 0; i <= kRingSegments; ++i)
				{
					XMFLOAT2 point;
					const bool visible = ProjectToScreen(RingPoint(transform.Position, u, v, length, i), point);
					if (visible && hasPrevious)
					{
						const float distance = DistanceToSegment(mouse, previous, point);
						if (distance < best)
						{
							best = distance;
							hit.Axis = axis;
						}
					}
					previous = point;
					hasPrevious = visible;
				}
				continue;
			}
			XMFLOAT2 end;
			if (ProjectToScreen(Add(transform.Position, axes[axis], length), end))
			{
				const float distance = DistanceToSegment(mouse, center, end);
				if (distance < best)
				{
					best = distance;
					hit.Axis = axis;
				}
			}
		}
		return hit;
	}

	void Editor::UpdateGizmo(bool mouseOverUi)
	{
		GameObject* object = m_Context.SceneToEdit->Find(m_Selection);
		if (object == nullptr || m_GizmoTool == GizmoTool::Select || !m_Context.Options->ShowUi)
		{
			m_GizmoAxis = -1;
			m_GizmoHover = -1;
			return;
		}
		const ImGuiIO& io = ImGui::GetIO();
		const XMFLOAT2 mouse = { io.MousePos.x, io.MousePos.y };
		Transform& transform = object->GetTransform();

		if (m_GizmoAxis < 0)
		{
			m_GizmoHover = mouseOverUi ? -1 : HitGizmo(mouse).Axis;
			if (m_GizmoHover >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				// A handle grabbed: remember how things were, to drag from.
				m_GizmoAxis = m_GizmoHover;
				m_GizmoStart = transform;
				m_GizmoMouseStart = mouse;
				XMVECTOR origin;
				XMVECTOR direction;
				GetMouseRay(mouse.x, mouse.y, origin, direction);
				XMFLOAT3 axes[3];
				GetGizmoAxes(transform, axes);
				if (m_GizmoTool == GizmoTool::Move && m_GizmoAxis < 3)
				{
					m_GizmoParamStart = ClosestOnLine(transform.Position, axes[m_GizmoAxis], origin, direction);
				}
				else if (m_GizmoTool == GizmoTool::Move)
				{
					const float dz = XMVectorGetZ(direction);
					const float t = std::fabs(dz) > 1e-4f ? (transform.Position.z - XMVectorGetZ(origin)) / dz : 0.f;
					m_GizmoGroundStart = { XMVectorGetX(origin) + XMVectorGetX(direction) * t, XMVectorGetY(origin) + XMVectorGetY(direction) * t };
				}
				else if (m_GizmoTool == GizmoTool::Rotate)
				{
					// The point on the ring nearest the mouse: the drag turns it along the ring.
					XMFLOAT3 u;
					XMFLOAT3 v;
					RingBasis(axes[m_GizmoAxis], u, v);
					const float length = GetGizmoLength(transform.Position);
					float best = 1.0e30f;
					for (int i = 0; i < kRingSegments; ++i)
					{
						const XMFLOAT3 world = RingPoint(transform.Position, u, v, length, i);
						XMFLOAT2 point;
						if (ProjectToScreen(world, point) && std::hypot(point.x - mouse.x, point.y - mouse.y) < best)
						{
							best = std::hypot(point.x - mouse.x, point.y - mouse.y);
							m_GizmoGrab = world;
						}
					}
				}
			}
		}
		else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			m_GizmoAxis = -1;
		}
		else
		{
			const bool snap = io.KeyCtrl;
			XMFLOAT3 axes[3];
			GetGizmoAxes(m_GizmoStart, axes);
			const float length = GetGizmoLength(m_GizmoStart.Position);
			XMFLOAT2 center;
			ProjectToScreen(m_GizmoStart.Position, center);
			const XMFLOAT2 moved = { mouse.x - m_GizmoMouseStart.x, mouse.y - m_GizmoMouseStart.y };
			XMVECTOR origin;
			XMVECTOR direction;
			GetMouseRay(mouse.x, mouse.y, origin, direction);
			switch (m_GizmoTool)
			{
			case GizmoTool::Move:
				if (m_GizmoAxis < 3)
				{
					// Along the axis: as far as the mouse ray's closest point has gone (Ctrl: 10 cm steps).
					float along = ClosestOnLine(m_GizmoStart.Position, axes[m_GizmoAxis], origin, direction) - m_GizmoParamStart;
					along = snap ? Snap(along, 10.f) : along;
					transform.Position = Add(m_GizmoStart.Position, axes[m_GizmoAxis], along);
				}
				else
				{
					// The centre: over its own height, under the mouse.
					const float dz = XMVectorGetZ(direction);
					if (std::fabs(dz) > 1e-4f)
					{
						const float t = (m_GizmoStart.Position.z - XMVectorGetZ(origin)) / dz;
						if (t > 0.f && t < 100000.f)
						{
							float x = m_GizmoStart.Position.x + XMVectorGetX(origin) + XMVectorGetX(direction) * t - m_GizmoGroundStart.x;
							float y = m_GizmoStart.Position.y + XMVectorGetY(origin) + XMVectorGetY(direction) * t - m_GizmoGroundStart.y;
							transform.Position.x = snap ? Snap(x, 10.f) : x;
							transform.Position.y = snap ? Snap(y, 10.f) : y;
						}
					}
				}
				break;
			case GizmoTool::Rotate:
			{
				// The mouse along the ring's direction at the grabbed point, half a degree a pixel (Ctrl: 15 degree steps).
				const XMVECTOR axis = XMLoadFloat3(&axes[m_GizmoAxis]);
				const XMVECTOR arm = XMVectorSubtract(XMLoadFloat3(&m_GizmoGrab), XMLoadFloat3(&m_GizmoStart.Position));
				XMFLOAT3 tangent;
				XMStoreFloat3(&tangent, XMVector3Normalize(XMVector3Cross(axis, arm)));
				XMFLOAT2 from;
				XMFLOAT2 to;
				if (!ProjectToScreen(m_GizmoGrab, from) || !ProjectToScreen(Add(m_GizmoGrab, tangent, length * 0.2f), to))
				{
					break;
				}
				const float tx = to.x - from.x;
				const float ty = to.y - from.y;
				const float tl = std::hypot(tx, ty);
				if (tl < 1e-3f)
				{
					break;
				}
				float degrees = (moved.x * tx + moved.y * ty) / tl * 0.5f;
				degrees = snap ? Snap(degrees, 15.f) : degrees;
				// A right-handed turn about each axis, as the angles count it (see Transform::GetRotationMatrix).
				transform.Roll = m_GizmoStart.Roll + (m_GizmoAxis == 0 ? degrees : 0.f);
				transform.Pitch = m_GizmoStart.Pitch - (m_GizmoAxis == 1 ? degrees : 0.f);
				transform.Yaw = m_GizmoStart.Yaw + (m_GizmoAxis == 2 ? degrees : 0.f);
				break;
			}
			case GizmoTool::Scale:
			{
				// Along the handle on screen: +150 px doubles it (Ctrl: 0.1 steps); the centre scales all three.
				float pixels = moved.x - moved.y;
				if (m_GizmoAxis < 3)
				{
					XMFLOAT2 end;
					if (ProjectToScreen(Add(m_GizmoStart.Position, axes[m_GizmoAxis], length), end))
					{
						const float sx = end.x - center.x;
						const float sy = end.y - center.y;
						const float sl = std::max(std::hypot(sx, sy), 1e-3f);
						pixels = (moved.x * sx + moved.y * sy) / sl;
					}
				}
				const float factor = std::max(1.f + pixels / 150.f, 0.01f);
				float* scales[3] = { &transform.Scale.x, &transform.Scale.y, &transform.Scale.z };
				const float starts[3] = { m_GizmoStart.Scale.x, m_GizmoStart.Scale.y, m_GizmoStart.Scale.z };
				for (int i = 0; i < 3; ++i)
				{
					if (m_GizmoAxis == 3 || m_GizmoAxis == i)
					{
						const float value = std::max(starts[i] * factor, 0.01f);
						*scales[i] = snap ? std::max(Snap(value, 0.1f), 0.1f) : value;
					}
				}
				break;
			}
			default:
				break;
			}
		}
		DrawGizmo();
	}

	void Editor::DrawGizmo()
	{
		const GameObject* object = m_Context.SceneToEdit->Find(m_Selection);
		XMFLOAT2 center;
		if (object == nullptr || m_GizmoTool == GizmoTool::Select || !ProjectToScreen(object->GetTransform().Position, center))
		{
			return;
		}
		const Transform& transform = object->GetTransform();
		const float length = GetGizmoLength(transform.Position);
		XMFLOAT3 axes[3];
		GetGizmoAxes(transform, axes);
		ImDrawList* list = ImGui::GetBackgroundDrawList();
		const int highlighted = m_GizmoAxis >= 0 ? m_GizmoAxis : m_GizmoHover;
		auto color = [&](int axis) { return axis == highlighted ? kGizmoActive : kGizmoColors[axis]; };
		const ImVec2 c(center.x, center.y);

		if (m_GizmoTool == GizmoTool::Rotate)
		{
			for (int axis = 0; axis < 3; ++axis)
			{
				XMFLOAT3 u;
				XMFLOAT3 v;
				RingBasis(axes[axis], u, v);
				XMFLOAT2 previous;
				bool hasPrevious = false;
				for (int i = 0; i <= kRingSegments; ++i)
				{
					XMFLOAT2 point;
					const bool visible = ProjectToScreen(RingPoint(transform.Position, u, v, length, i), point);
					if (visible && hasPrevious)
					{
						list->AddLine(ImVec2(previous.x, previous.y), ImVec2(point.x, point.y), color(axis), axis == highlighted ? 3.5f : 2.f);
					}
					previous = point;
					hasPrevious = visible;
				}
			}
			char text[64];
			std::snprintf(text, sizeof(text), "yaw %.0f  pitch %.0f  roll %.0f", transform.Yaw, transform.Pitch, transform.Roll);
			list->AddText(ImVec2(c.x + 12.f, c.y + 12.f), IM_COL32(255, 255, 255, 220), text);
			return;
		}
		for (int axis = 0; axis < 3; ++axis)
		{
			XMFLOAT2 end;
			if (!ProjectToScreen(Add(transform.Position, axes[axis], length), end))
			{
				continue;
			}
			const ImVec2 e(end.x, end.y);
			const float thickness = axis == highlighted ? 3.5f : 2.5f;
			list->AddLine(c, e, color(axis), thickness);
			const float dx = e.x - c.x;
			const float dy = e.y - c.y;
			const float dl = std::max(std::hypot(dx, dy), 1e-3f);
			const ImVec2 along(dx / dl, dy / dl);
			const ImVec2 across(-along.y, along.x);
			if (m_GizmoTool == GizmoTool::Move)
			{
				// An arrowhead.
				list->AddTriangleFilled(ImVec2(e.x + along.x * 12.f, e.y + along.y * 12.f), ImVec2(e.x + across.x * 6.f, e.y + across.y * 6.f),
					ImVec2(e.x - across.x * 6.f, e.y - across.y * 6.f), color(axis));
			}
			else
			{
				list->AddRectFilled(ImVec2(e.x - 5.f, e.y - 5.f), ImVec2(e.x + 5.f, e.y + 5.f), color(axis));
			}
		}
		// The centre: move over its height (a square) / scale all three (a box).
		list->AddRectFilled(ImVec2(c.x - 6.f, c.y - 6.f), ImVec2(c.x + 6.f, c.y + 6.f), (highlighted == 3 ? kGizmoActive : kGizmoColors[3]) & 0xC0FFFFFF);
		if (m_GizmoTool == GizmoTool::Scale)
		{
			char text[64];
			std::snprintf(text, sizeof(text), "%.2f  %.2f  %.2f", transform.Scale.x, transform.Scale.y, transform.Scale.z);
			list->AddText(ImVec2(c.x + 12.f, c.y + 12.f), IM_COL32(255, 255, 255, 220), text);
		}
	}

	std::optional<XMFLOAT2> Editor::IntersectGround(FXMVECTOR origin, FXMVECTOR direction)
	{
		const float directionZ = XMVectorGetZ(direction);
		if (directionZ > -1e-4f)
		{
			return std::nullopt;	// parallel to the ground or looking up
		}
		const float distance = -XMVectorGetZ(origin) / directionZ;
		if (distance < 0.f || distance > 100000.f)
		{
			return std::nullopt;
		}
		const XMVECTOR hit = XMVectorAdd(origin, XMVectorScale(direction, distance));
		return XMFLOAT2{ XMVectorGetX(hit), XMVectorGetY(hit) };
	}

	GameObject::Id Editor::PickObject(FXMVECTOR origin, FXMVECTOR direction) const
	{
		// Each mesh part is tested as its bounding box, turned and scaled with the part: the ray is moved
		// into the part's own space instead (inverse world matrix), where the box is axis-aligned. Spheres
		// were not enough: a 105 m stand's bounding sphere covers half the pitch.
		GameObject::Id best = GameObject::kInvalidId;
		float bestDistance = FLT_MAX;
		for (const std::unique_ptr<GameObject>& object : m_Context.SceneToEdit->GetObjects())
		{
			const MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
			if (!object->IsActive() || renderer == nullptr || !renderer->Visible)
			{
				continue;
			}
			const XMMATRIX objectWorld = object->GetTransform().GetMatrix();
			for (const MeshPart& part : renderer->Parts)
			{
				if (part.Geometry == nullptr)
				{
					continue;
				}
				const XMMATRIX inverseWorld = XMMatrixInverse(nullptr, MeshRenderer::GetPartMatrix(part, objectWorld));
				const XMVECTOR localOrigin = XMVector3TransformCoord(origin, inverseWorld);
				const XMVECTOR localDirection = XMVector3TransformNormal(direction, inverseWorld);
				// localDirection is not normalised, so the distance stays in world units along the original ray.
				const float distance = IntersectRayBox(localOrigin, localDirection, part.Geometry->GetBoundsMin(), part.Geometry->GetBoundsMax());
				if (distance >= 0.f && distance < bestDistance)
				{
					bestDistance = distance;
					best = object->GetId();
				}
			}
		}
		return best;
	}

	void Editor::HandleViewportInput(bool mouseOverUi, bool keyboardOverUi)
	{
		RenderOptions& options = *m_Context.Options;

		// An exported game: the game's keys only. Its Exit button still arrives as a stop request.
		if (m_ExportedGame)
		{
			ProcessPlayRequests();
			return;
		}

		// Play / Stop asked for last frame (button, key, Esc) happen here, before any panel walks the scene.
		if (!keyboardOverUi && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false))
		{
			RequestTogglePlay();
		}
		if (!keyboardOverUi && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false))
		{
			SaveAll();
		}
		ProcessPlayRequests();

		// Ctrl+Z: back to before the last scene change (not while playing: Stop undoes play anyway).
		if (!m_Playing && !keyboardOverUi && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, true))
		{
			m_UndoRequested = true;
		}
		if (m_UndoRequested)
		{
			m_UndoRequested = false;
			if (!m_Playing)
			{
				Undo();
			}
		}

		// Tab hides / shows the editor in every mode, playing too (the game's menu key is Esc).
		if (!keyboardOverUi && ImGui::IsKeyPressed(ImGuiKey_Tab, false))
		{
			options.ShowUi = !options.ShowUi;
		}
		// F1 or F11: full screen (no border), also while playing.
		if (!keyboardOverUi && (ImGui::IsKeyPressed(ImGuiKey_F1, false) || ImGui::IsKeyPressed(ImGuiKey_F11, false)) && m_Context.AppWindow != nullptr)
		{
			m_Context.AppWindow->SetFullScreen(!m_Context.AppWindow->IsFullScreen());
		}
		// F3: the AI debugger's 3D view (cones, beliefs), also while playing.
		if (!keyboardOverUi && ImGui::IsKeyPressed(ImGuiKey_F3, false))
		{
			m_AiDraw = !m_AiDraw;
		}

		// No picking or dragging while playing in first person: the mouse is the player's, or the
		// game's menus are using it.
		if (m_Playing && !m_FreeCameraInPlay)
		{
			m_DragCandidate = false;
			m_Dragging = false;
			return;
		}

		if (m_Context.ViewCamera->IsLooking())
		{
			m_DragCandidate = false;
			m_Dragging = false;
			m_GizmoAxis = -1;
			m_GizmoHover = -1;
			if (m_Context.Options->ShowUi)
			{
				DrawGizmo();	// still shown while flying, just not grabbable
			}
			return;
		}

		// ---- Hotkeys ----
		if (!keyboardOverUi)
		{
			if (m_Selection != GameObject::kInvalidId)
			{
				if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
				{
					DeleteSelection();
				}
				else if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false))
				{
					DuplicateSelection();
				}
			}
		}

		// ---- The gizmo: Q W E R pick the tool; a drag on a handle is the gizmo's, not a selection ----
		if (!keyboardOverUi && !ImGui::GetIO().KeyCtrl && m_GizmoAxis < 0)
		{
			if (ImGui::IsKeyPressed(ImGuiKey_Q, false))
			{
				m_GizmoTool = GizmoTool::Select;
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_W, false))
			{
				m_GizmoTool = GizmoTool::Move;
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_E, false))
			{
				m_GizmoTool = GizmoTool::Rotate;
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_R, false))
			{
				m_GizmoTool = GizmoTool::Scale;
			}
		}
		UpdateGizmo(mouseOverUi);
		if (m_GizmoAxis >= 0)
		{
			m_DragCandidate = false;
			m_Dragging = false;
			return;
		}

		// ---- Click to select, drag to move ----
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !mouseOverUi)
		{
			XMVECTOR origin;
			XMVECTOR direction;
			GetMouseRay(mouse.x, mouse.y, origin, direction);
			m_Selection = PickObject(origin, direction);

			// Remember where on the ground the object was grabbed, so it does not jump to the cursor.
			m_DragCandidate = false;
			if (GameObject* object = m_Context.SceneToEdit->Find(m_Selection))
			{
				if (const std::optional<XMFLOAT2> hit = IntersectGround(origin, direction))
				{
					const XMFLOAT3& position = object->GetTransform().Position;
					m_DragOffset = { position.x - hit->x, position.y - hit->y };
					m_DragCandidate = true;
				}
			}
		}

		if (m_DragCandidate && ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			// A click that does not move is only a selection; start moving once the mouse travels a few pixels.
			if (!m_Dragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
			{
				m_Dragging = true;
			}
			GameObject* object = m_Context.SceneToEdit->Find(m_Selection);
			if (m_Dragging && object != nullptr)
			{
				XMVECTOR origin;
				XMVECTOR direction;
				GetMouseRay(mouse.x, mouse.y, origin, direction);
				if (const std::optional<XMFLOAT2> hit = IntersectGround(origin, direction))
				{
					XMFLOAT3& position = object->GetTransform().Position;
					position.x = hit->x + m_DragOffset.x;
					position.y = hit->y + m_DragOffset.y;
				}
			}
		}

		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			m_DragCandidate = false;
			m_Dragging = false;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Panels
	// ---------------------------------------------------------------------------------------------

	void Editor::Draw(float deltaSeconds)
	{
		// The selected object may have been destroyed.
		if (m_Selection != GameObject::kInvalidId && m_Context.SceneToEdit->Find(m_Selection) == nullptr)
		{
			m_Selection = GameObject::kInvalidId;
		}

		if (m_ExportedGame)
		{
			return;		// no editor in a player's game
		}
		m_SmoothedFrameMs += (deltaSeconds * 1000.f - m_SmoothedFrameMs) * 0.05f;
		m_StatusTime = std::max(m_StatusTime - deltaSeconds, 0.f);
		UpdateModifiedFlag(deltaSeconds);
		UpdateUndo(deltaSeconds);

		// While the game has the mouse the panels are out of the way (Esc opens the game's menu, and
		// they are back unless Tab has hidden them). The HUD itself is drawn by UpdateGameView, after
		// the game has moved.
		if (IsGameInputActive())
		{
			return;
		}
		if (!m_Context.Options->ShowUi)
		{
			return;
		}

		DrawMainMenu();
		DrawExportDialog();
		DrawPlayToolbar();
		if (m_ShowHierarchy)
		{
			DrawHierarchy();
		}
		if (m_ShowInspector)
		{
			DrawInspector();
		}
		if (m_ShowGrass)
		{
			DrawGrassPanel();
		}
		if (m_ShowStats)
		{
			DrawStats(deltaSeconds);
		}
		if (m_ShowAudio)
		{
			DrawAudioPanel();
		}
		if (m_ShowAi)
		{
			DrawAiPanel();
		}
		if (m_ShowTreeEditor)
		{
			m_TreeEditor.Draw(&m_ShowTreeEditor);
		}
		if (m_ShowJobs)
		{
			DrawJobsPanel();
		}
		if (m_ShowBenchmark && m_Context.Bench != nullptr)
		{
			DrawBenchmarkPanel();
		}
		if (m_ShowHelp)
		{
			DrawHelp();
		}
		if (m_ShowDemo)
		{
			ImGui::ShowDemoWindow(&m_ShowDemo);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// File > Export game...
	// ---------------------------------------------------------------------------------------------

	void Editor::DrawExportDialog()
	{
		if (m_OpenExportDialog)
		{
			m_OpenExportDialog = false;
			if (m_ExportName[0] == '\0')
			{
				const std::string name = m_Context.Game != nullptr ? m_Context.Game->GetGameName() : std::string("Game");
				std::snprintf(m_ExportName, sizeof(m_ExportName), "%s", name.c_str());
				std::snprintf(m_ExportFolder, sizeof(m_ExportFolder), "Export\\%s", name.c_str());
			}
			m_HaveExportResult = false;
			ImGui::OpenPopup("Export game");
		}

		ImGui::SetNextWindowSize(ImVec2(560.f, 0.f), ImGuiCond_Appearing);
		if (!ImGui::BeginPopupModal("Export game", nullptr, ImGuiWindowFlags_NoSavedSettings))
		{
			return;
		}

		const bool busy = m_ExportCountdown > 0;
		ImGui::TextWrapped("A folder a player can run without Visual Studio: the exe, the shaders compiled now, "
			"the scene and the grass / sky / view settings as they are in the editor (saved or not), and the sounds.");
		ImGui::Spacing();

		ImGui::BeginDisabled(busy);
		ImGui::InputText("Name", m_ExportName, sizeof(m_ExportName));
		ImGui::InputText("Folder", m_ExportFolder, sizeof(m_ExportFolder));
		ImGui::EndDisabled();
		std::error_code code;
		const std::filesystem::path folder = std::filesystem::absolute(PathFromUtf8(m_ExportFolder), code);
		ImGui::TextDisabled("%s", PathToUtf8(folder).c_str());

		const bool validName = IsValidGameName(m_ExportName);
		if (!validName)
		{
			ImGui::TextColored(ImVec4(1.f, 0.55f, 0.4f, 1.f), "Name: 1-64 letters, digits, spaces, '-' or '_'");
		}
		if (std::filesystem::exists(folder / "game.json", code))
		{
			ImGui::TextColored(ImVec4(1.f, 0.85f, 0.4f, 1.f), "An earlier export is there: it will be replaced.");
		}
#if defined(_DEBUG)
		ImGui::TextColored(ImVec4(1.f, 0.85f, 0.4f, 1.f), "This is a Debug build: the export needs the debug runtime and the D3D12 "
			"debug layer, so it only runs on a developer's PC. Build Release to export for players.");
#endif
		if (m_SceneModified)
		{
			ImGui::TextDisabled("The scene has unsaved changes: the export takes them as they are.");
		}
		ImGui::Spacing();

		if (busy)
		{
			ImGui::TextUnformatted("Exporting... (compiling the shaders, optimised)");
			// Show that line for a frame before the export blocks the program for a few seconds.
			if (--m_ExportCountdown == 0)
			{
				RunExport();
			}
		}
		else if (m_HaveExportResult)
		{
			const ImVec4 colour = m_ExportResult.Succeeded ? ImVec4(0.5f, 1.f, 0.5f, 1.f) : ImVec4(1.f, 0.55f, 0.4f, 1.f);
			ImGui::PushStyleColor(ImGuiCol_Text, colour);
			ImGui::TextWrapped("%s", m_ExportResult.Message.c_str());
			ImGui::PopStyleColor();
			for (const std::string& warning : m_ExportResult.Warnings)
			{
				ImGui::TextWrapped("Note: %s", warning.c_str());
			}
		}

		ImGui::Spacing();
		ImGui::BeginDisabled(busy || !validName || m_ExportFolder[0] == '\0');
		if (ImGui::Button("Export", ImVec2(120.f, 0.f)))
		{
			m_ExportCountdown = 2;
			m_HaveExportResult = false;
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(busy || !(m_HaveExportResult && m_ExportResult.Succeeded));
		if (ImGui::Button("Open folder", ImVec2(120.f, 0.f)))
		{
			ShellExecuteW(nullptr, L"open", folder.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(busy);
		if (ImGui::Button("Close", ImVec2(120.f, 0.f)))
		{
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndDisabled();
		ImGui::EndPopup();
	}

	void Editor::RunExport()
	{
		wchar_t exePath[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, exePath, MAX_PATH);

		GameExportJob job;
		std::error_code code;
		job.OutputFolder = std::filesystem::absolute(PathFromUtf8(m_ExportFolder), code);
		job.GameName = m_ExportName;
		job.ExePath = exePath;
		job.AssetsFolder = std::filesystem::absolute("assets", code);	// where the sounds were loaded from
		job.SceneText = WriteJson(SceneSerializer::Save(GetSceneToSave(), GetSerializationContext()));
		job.SettingsText = WriteJson(CollectSettings());
		job.GameReadme = m_Context.Game != nullptr ? m_Context.Game->GetReadme() : std::string();
#if defined(_DEBUG)
		job.Configuration = "Debug";
#else
		job.Configuration = "Release";
#endif
		job.ExportShaders = [](const std::filesystem::path& shaderFolder) { return ExportCompiledShaders(shaderFolder.wstring()); };

		m_ExportResult = ExportGame(job);
		m_HaveExportResult = true;
		// Only what this PC compiled can be exported: without mesh shaders here, the game has the compute path only.
		if (m_ExportResult.Succeeded && m_Context.Grass != nullptr && !m_Context.Grass->IsMeshShaderSupported())
		{
			m_ExportResult.Warnings.push_back("this GPU has no mesh shaders, so the export has the compute grass path only");
		}
		SetStatus(m_ExportResult.Message);
	}

	void Editor::DrawMainMenu()
	{
		if (!ImGui::BeginMainMenuBar())
		{
			return;
		}

		Scene& scene = *m_Context.SceneToEdit;
		const bool hasSelection = m_Selection != GameObject::kInvalidId;

		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem("Save scene and settings", "Ctrl+S"))
			{
				SaveAll();
			}
			if (ImGui::MenuItem("Reload saved scene", nullptr, false, !m_Playing))
			{
				if (LoadScene())
				{
					m_Selection = GameObject::kInvalidId;
					SetStatus(std::string("Loaded ") + kScenePath);
				}
				else
				{
					SetStatus(std::string("No saved scene at ") + kScenePath);
				}
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Export game...", nullptr, false, !m_Playing))
			{
				m_OpenExportDialog = true;
			}
			ImGui::Separator();
			ImGui::TextDisabled("Scene:     %s", kScenePath);
			ImGui::TextDisabled("Settings:  %s (grass, sky, shadows, audio: Ctrl+S only)", kSettingsPath);
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Edit"))
		{
			if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !m_Playing && !m_UndoSteps.empty()))
			{
				m_UndoRequested = true;
			}
			ImGui::TextDisabled("Keeps the last %zu scene changes (%zu now)", kUndoSteps, m_UndoSteps.size());
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Scene"))
		{
			if (ImGui::MenuItem("Empty scene"))
			{
				scene.Clear();
				m_Selection = GameObject::kInvalidId;
			}
			if (ImGui::MenuItem("Reset to start scene"))
			{
				scene.Clear();
				CreateStartScene();
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("GameObject"))
		{
			ImGui::SeparatorText("Create where the camera looks");
			m_Context.Game->DrawCreateMenu(*this);
			ImGui::SeparatorText("Selected object");
			if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, hasSelection))
			{
				DuplicateSelection();
			}
			if (ImGui::MenuItem("Delete", "Del", false, hasSelection))
			{
				DeleteSelection();
			}
			if (ImGui::MenuItem("Focus camera", "double-click", false, hasSelection))
			{
				FocusOn(m_Selection);
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Window"))
		{
			if (m_Context.AppWindow != nullptr)
			{
				bool fullScreen = m_Context.AppWindow->IsFullScreen();
				if (ImGui::MenuItem("Full screen", "F1 / F11", &fullScreen))
				{
					m_Context.AppWindow->SetFullScreen(fullScreen);
				}
				ImGui::Separator();
			}
			ImGui::MenuItem("Hierarchy", nullptr, &m_ShowHierarchy);
			ImGui::MenuItem("Inspector", nullptr, &m_ShowInspector);
			ImGui::MenuItem("Grass and rendering", nullptr, &m_ShowGrass);
			ImGui::MenuItem("Stats", nullptr, &m_ShowStats);
			ImGui::MenuItem("Audio", nullptr, &m_ShowAudio);
			ImGui::MenuItem("AI debugger", nullptr, &m_ShowAi);
			ImGui::MenuItem("Behaviour tree editor", nullptr, &m_ShowTreeEditor);
			ImGui::MenuItem("AI in 3D", "F3", &m_AiDraw);
			if (ImGui::BeginMenu("Performance overlay"))
			{
				RenderOptions& options = *m_Context.Options;
				ImGui::MenuItem("Show", "F2", &options.ShowPerfOverlay);
				ImGui::Separator();
				for (int corner = 0; corner < 4; ++corner)
				{
					if (ImGui::MenuItem(PerfOverlay::GetCornerName((PerfOverlay::Corner)corner), nullptr, options.PerfOverlayCorner == corner))
					{
						options.PerfOverlayCorner = corner;
					}
				}
				ImGui::Separator();
				ImGui::SetNextItemWidth(140.f);
				ImGui::SliderFloat("Text size", &options.PerfOverlayScale, 0.75f, 2.5f, "%.2f");
				ImGui::TextDisabled("Stays on with the editor hidden (Tab) and in play mode.");
				ImGui::EndMenu();
			}
			ImGui::MenuItem("Jobs", nullptr, &m_ShowJobs);
			ImGui::MenuItem("Benchmark", nullptr, &m_ShowBenchmark);
			ImGui::Separator();
			ImGui::MenuItem("ImGui demo", nullptr, &m_ShowDemo);
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Help"))
		{
			ImGui::MenuItem("Controls", nullptr, &m_ShowHelp);
			ImGui::EndMenu();
		}

		const char* unsaved = m_SceneModified && m_SettingsModified ? "   |   scene and settings not saved (Ctrl+S)"
			: m_SceneModified ? "   |   scene not saved (Ctrl+S)" : m_SettingsModified ? "   |   settings not saved (Ctrl+S)" : "";
		ImGui::TextDisabled("   %zu objects%s   |   Tab hides the UI%s", scene.GetObjects().size(), unsaved,
			m_Playing ? "   |   PLAYING: changes are undone on Stop" : "");
		if (m_StatusTime > 0.f)
		{
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(0.5f, 1.f, 0.6f, 1.f), "   %s", m_StatusText.c_str());
		}
		ImGui::EndMainMenuBar();
	}

	void Editor::DrawToolbarButtons()
	{
		m_Context.Game->DrawCreateToolbar(*this);
	}

	void Editor::DrawHierarchy()
	{
		ImGui::SetNextWindowPos(ImVec2(10.f, 30.f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(300.f, 330.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Hierarchy", &m_ShowHierarchy))
		{
			ImGui::End();
			return;
		}

		DrawToolbarButtons();
		ImGui::Separator();

		Scene& scene = *m_Context.SceneToEdit;
		if (scene.GetObjects().empty())
		{
			ImGui::TextDisabled("The scene is empty.");
			ImGui::TextDisabled("Use the buttons above or the GameObject menu.");
		}

		// Changing the object list while walking it would invalidate the loop, so actions wait until after.
		GameObject::Id focusId = GameObject::kInvalidId;
		GameObject::Id duplicateId = GameObject::kInvalidId;
		GameObject::Id deleteId = GameObject::kInvalidId;

		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			const GameObject::Id id = object->GetId();
			ImGui::PushID((int)id);

			if (!object->IsActive())
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
			}
			char label[160];
			const char* kind = m_Context.Game->GetObjectKind(*object);
			std::snprintf(label, sizeof(label), "%s   (%s)", object->GetName().c_str(), kind != nullptr ? kind : "object");
			if (ImGui::Selectable(label, id == m_Selection, ImGuiSelectableFlags_AllowDoubleClick))
			{
				m_Selection = id;
				if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
				{
					focusId = id;
				}
			}
			if (!object->IsActive())
			{
				ImGui::PopStyleColor();
			}

			// Drag an object onto an object slot (the Game Manager's Ball, templates).
			if (ImGui::BeginDragDropSource())
			{
				const GameObject::Id dragged = id;
				ImGui::SetDragDropPayload(editor::kObjectPayload, &dragged, sizeof(dragged));
				ImGui::Text("%s", object->GetName().c_str());
				ImGui::EndDragDropSource();
			}

			if (ImGui::BeginPopupContextItem())
			{
				m_Selection = id;
				if (ImGui::MenuItem("Focus camera"))
				{
					focusId = id;
				}
				if (ImGui::MenuItem("Duplicate"))
				{
					duplicateId = id;
				}
				if (ImGui::MenuItem("Delete"))
				{
					deleteId = id;
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();
		}

		if (focusId != GameObject::kInvalidId)
		{
			FocusOn(focusId);
		}
		if (duplicateId != GameObject::kInvalidId)
		{
			m_Selection = duplicateId;
			DuplicateSelection();
		}
		if (deleteId != GameObject::kInvalidId)
		{
			m_Selection = deleteId;
			DeleteSelection();
		}

		ImGui::End();
	}

	void Editor::DrawInspector()
	{
		ImGui::SetNextWindowPos(ImVec2(10.f, 370.f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(360.f, 500.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Inspector", &m_ShowInspector))
		{
			ImGui::End();
			return;
		}

		GameObject* object = m_Context.SceneToEdit->Find(m_Selection);
		if (object == nullptr)
		{
			ImGui::TextDisabled("Nothing selected.");
			ImGui::TextDisabled("Click an object in the 3D view or in the Hierarchy.");
			ImGui::End();
			return;
		}

		// ---- Object ----
		char name[128];
		std::snprintf(name, sizeof(name), "%s", object->GetName().c_str());
		if (ImGui::InputText("Name", name, sizeof(name)))
		{
			object->SetName(name);
		}
		bool active = object->IsActive();
		if (ImGui::Checkbox("Active", &active))
		{
			object->SetActive(active);
		}
		ImGui::SameLine();
		ImGui::TextDisabled("   id %u", object->GetId());

		// ---- Transform ----
		if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
		{
			Transform& transform = object->GetTransform();
			ImGui::DragFloat3("Position (cm)", &transform.Position.x, 1.f, 0.f, 0.f, "%.1f");
			float rotation[3] = { transform.Yaw, transform.Pitch, transform.Roll };
			if (ImGui::DragFloat3("Yaw / pitch / roll", rotation, 0.5f, -360.f, 360.f, "%.1f"))
			{
				transform.Yaw = rotation[0];
				transform.Pitch = rotation[1];
				transform.Roll = rotation[2];
			}
			ImGui::DragFloat3("Scale", &transform.Scale.x, 0.01f, 0.01f, 100.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);

			if (ImGui::Button("Put on ground"))
			{
				// Most things are built with their feet at z = 0; a ball rests on its radius.
				float clearance = 0.f;
				for (const std::unique_ptr<Component>& component : object->GetComponents())
				{
					clearance = std::max(clearance, component->GetGroundClearance());
				}
				transform.Position.z = clearance * transform.Scale.z;
			}
			ImGui::SameLine();
			if (ImGui::Button("Face camera"))
			{
				const XMFLOAT3& cameraPosition = m_Context.ViewCamera->GetPosition();
				transform.Yaw = XMConvertToDegrees(std::atan2(cameraPosition.y - transform.Position.y, cameraPosition.x - transform.Position.x));
			}
			ImGui::SameLine();
			if (ImGui::Button("Focus camera"))
			{
				FocusOn(object->GetId());
			}
		}

		// ---- Components ----
		const std::vector<std::unique_ptr<Component>>& components = object->GetComponents();
		for (size_t i = 0; i < components.size(); ++i)
		{
			Component& component = *components[i];
			ImGui::PushID((int)i);
			if (ImGui::CollapsingHeader(component.GetTypeName(), ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (editor::DrawComponentInspector(component, { *m_Context.Meshes, *m_Context.SceneToEdit }))
				{
					component.OnValidate();
				}
			}
			ImGui::PopID();
		}

		ImGui::Separator();
		if (ImGui::Button("Duplicate"))
		{
			DuplicateSelection();
		}
		ImGui::SameLine();
		if (ImGui::Button("Delete"))
		{
			DeleteSelection();
		}

		ImGui::End();
	}

	void Editor::DrawGrassPanel()
	{
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 370.f, viewport->WorkPos.y + 10.f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(360.f, 560.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Grass and rendering", &m_ShowGrass))
		{
			ImGui::End();
			return;
		}

		GrassRenderer& grass = *m_Context.Grass;
		RenderOptions& options = *m_Context.Options;

		// ---- Rendering switches (the same as the hotkeys) ----
		bool enabled = grass.IsEnabled();
		if (ImGui::Checkbox("Grass (G)", &enabled))
		{
			grass.SetEnabled(enabled);
		}

		int path = grass.GetPath() == GrassRenderer::Path::Compute ? 0 : 1;
		bool pathChanged = ImGui::RadioButton("Compute path", &path, 0);
		ImGui::SameLine();
		ImGui::BeginDisabled(!grass.IsMeshShaderPathAvailable());
		pathChanged |= ImGui::RadioButton("Mesh shader path (M)", &path, 1);
		ImGui::EndDisabled();
		if (pathChanged)
		{
			grass.SetPath(path == 0 ? GrassRenderer::Path::Compute : GrassRenderer::Path::MeshShader);
		}

		int view = (int)options.DebugMode;
		const char* views[DEBUG_MODE_COUNT] = { "Off", "LOD", "Tiles", "Normals", "Shadow cascades" };
		if (ImGui::Combo("Debug view (L)", &view, views, DEBUG_MODE_COUNT))
		{
			options.DebugMode = (uint32_t)view;
		}
		ImGui::Checkbox("Freeze culling (F)", &options.FreezeCulling);
		ImGui::SameLine();
		ImGui::Checkbox("VSync (V)", &options.VSync);

		// ---- Live grass settings ----
		GrassSettings& s = grass.EditSettings();
		ImGui::Spacing();
		ImGui::TextDisabled("Changes apply on the next frame.");

		if (ImGui::CollapsingHeader("Blade shape", ImGuiTreeNodeFlags_DefaultOpen))
		{
			ImGui::SliderFloat("Height (cm)", &s.BladeHeight, 0.5f, 25.f, "%.1f");
			ImGui::SliderFloat("Height variation", &s.HeightVariation, 0.f, 1.f);
			ImGui::SliderFloat("Width (cm)", &s.BladeWidth, 0.1f, 5.f, "%.2f");
			ImGui::SliderFloat("Tilt", &s.Tilt, 0.f, 1.f);
			ImGui::SliderFloat("Tilt variation", &s.TiltVariation, 0.f, 0.5f);
			ImGui::SliderFloat("Bend", &s.Bend, 0.f, 1.f);
			ImGui::SliderFloat("Normal rounding", &s.NormalRounding, 0.f, 1.f);
			ImGui::SliderFloat("View thickening", &s.ViewThickening, 0.f, 2.f);
		}
		if (ImGui::CollapsingHeader("Clumps"))
		{
			ImGui::SliderFloat("Clump size (cm)", &s.ClumpSize, 5.f, 200.f, "%.0f");
			ImGui::SliderFloat("Pull to centre", &s.ClumpPull, 0.f, 0.5f);
			ImGui::SliderFloat("Height variation##clump", &s.ClumpHeightVariation, 0.f, 0.5f);
			ImGui::SliderFloat("Shared facing", &s.ClumpFacing, 0.f, 1.f);
		}
		if (ImGui::CollapsingHeader("Mowing stripes and colour"))
		{
			ImGui::SliderFloat("Stripe width (cm)", &s.StripeWidth, 100.f, 2000.f, "%.0f");
			ImGui::SliderFloat("Mow strength", &s.MowStrength, 0.f, 1.f);
			ImGui::SliderFloat("Stripe contrast", &s.StripeContrast, 0.f, 1.f);
			ImGui::SliderFloat("Colour variation", &s.ColorVariation, 0.f, 0.5f);
			ImGui::SliderFloat("Line half width (cm)", &s.LineHalfWidth, 1.f, 20.f, "%.1f");
		}
		if (ImGui::CollapsingHeader("Wind"))
		{
			float direction[2] = { s.WindDirectionX, s.WindDirectionY };
			if (ImGui::SliderFloat2("Direction (x, y)", direction, -1.f, 1.f))
			{
				s.WindDirectionX = direction[0];
				s.WindDirectionY = direction[1];
			}
			ImGui::SliderFloat("Strength", &s.WindStrength, 0.f, 1.f);
			ImGui::SliderFloat("Gust speed (cm/s)", &s.WindSpeed, 0.f, 2000.f, "%.0f");
			ImGui::SliderFloat("Gust scale", &s.WindNoiseScale, 0.0005f, 0.02f, "%.4f", ImGuiSliderFlags_Logarithmic);
			ImGui::SliderFloat("Bob amplitude", &s.BobAmplitude, 0.f, 1.f);
			ImGui::SliderFloat("Bob speed", &s.BobSpeed, 0.f, 20.f);
		}
		if (ImGui::CollapsingHeader("Sun and sky"))
		{
			SkySettings& sky = options.Sky;
			ImGui::SliderFloat("Sun height", &sky.SunElevation, 1.f, 89.f, "%.0f deg");
			ImGui::SliderFloat("Sun direction", &sky.SunAzimuth, 0.f, 360.f, "%.0f deg");
			ImGui::SetItemTooltip("Compass direction towards the sun: 0 = +X, 90 = +Y.");
			ImGui::Checkbox("Sun ahead of the run (ENDLESS)", &sky.SunAhead);
			ImGui::SetItemTooltip("During an ENDLESS run the sun is ahead, turned a little to the side: you run\nfrom the dead zone towards it, and the far grass ahead is backlit.");
			ImGui::BeginDisabled(!sky.SunAhead);
			ImGui::SliderFloat("Ahead: to the side", &sky.SunAheadSide, -90.f, 90.f, "%.0f deg");
			ImGui::SetItemTooltip("0: straight ahead (strongest glow, players against the light). Positive: to the left.");
			ImGui::SliderFloat("Ahead: height", &sky.SunAheadElevation, 1.f, 89.f, "%.0f deg");
			ImGui::EndDisabled();
			editor::ColorEditLinear("Sky overhead", sky.ZenithColor);
			editor::ColorEditLinear("Sky at the horizon", sky.HorizonColor);
			ImGui::SliderFloat("Sun disc size", &sky.SunDiscRadius, 0.1f, 3.f, "%.2f deg");
			ImGui::SliderFloat("Sun disc brightness", &sky.SunDiscBrightness, 0.f, 50.f, "%.1f");
		}
		if (ImGui::CollapsingHeader("Shadows"))
		{
			ShadowSettings& shadows = options.Shadows;
			ImGui::Checkbox("Sun shadows", &shadows.Enabled);
			ImGui::BeginDisabled(!shadows.Enabled);
			ImGui::TextDisabled("What casts them");
			ImGui::Checkbox("Players, bots, ball", &shadows.ObjectsCast);
			ImGui::SetItemTooltip("Objects whose Mesh Renderer casts as \"Object\".");
			ImGui::SameLine();
			ImGui::Checkbox("Stands", &shadows.SceneryCast);
			ImGui::SetItemTooltip("Objects whose Mesh Renderer casts as \"Scenery\".");
			ImGui::SameLine();
			ImGui::Checkbox("Grass", &shadows.GrassCasts);
			ImGui::SetItemTooltip("The near blades. Each blade is only a few texels in the first cascade,\nso this is the shadow of the grass as a whole more than of single blades.");
			ImGui::BeginDisabled(!shadows.GrassCasts);
			ImGui::SliderInt("Grass in cascades", &shadows.GrassCascades, 1, shadows.CascadeCount);
			float grassFadeMetres = shadows.GrassShadowFade / 100.f;
			if (ImGui::SliderFloat("Grass on grass fades by", &grassFadeMetres, 1.f, 100.f, "%.0f m", ImGuiSliderFlags_Logarithmic))
			{
				shadows.GrassShadowFade = grassFadeMetres * 100.f;
			}
			ImGui::SetItemTooltip("The blades' shadows on other blades and on the ground fade out by this\ndistance, before the near blades and the grass cascades end (else a\nring shows where they stop). Players' and stands' shadows are not affected.");
			ImGui::EndDisabled();

			ImGui::TextDisabled("Shadow map");
			ImGui::SliderInt("Cascades", &shadows.CascadeCount, 1, SHADOW_MAX_CASCADES);
			int resolution = shadows.Resolution <= 1024 ? 0 : (shadows.Resolution <= 2048 ? 1 : 2);
			const char* resolutions[] = { "1024", "2048", "4096" };
			if (ImGui::Combo("Resolution", &resolution, resolutions, 3))
			{
				shadows.Resolution = 1024 << resolution;
			}
			ImGui::SetItemTooltip("Texels per side of each cascade. 4096 x 4 cascades is 256 MB of video memory.");
			float distanceMetres = shadows.Distance / 100.f;
			if (ImGui::SliderFloat("Distance", &distanceMetres, 10.f, 1500.f, "%.0f m", ImGuiSliderFlags_Logarithmic))
			{
				shadows.Distance = distanceMetres * 100.f;
			}
			ImGui::SetItemTooltip("No shadows beyond this distance from the camera. Further spreads the\nsame texels over more ground: blurrier shadows close up.");
			ImGui::SliderFloat("Fade out", &shadows.FadeFraction, 0.f, 0.5f, "%.2f of the distance");
			ImGui::SliderFloat("Split: even .. log", &shadows.SplitBlend, 0.f, 1.f);
			ImGui::SetItemTooltip("How the view is cut into cascades. Towards 1 the near cascades get\nsmaller and sharper, the far ones bigger.");

			ImGui::TextDisabled("Look");
			ImGui::SliderFloat("Softness", &shadows.Softness, 0.f, 4.f, "%.1f texels");
			ImGui::SliderFloat("Normal bias", &shadows.NormalBias, 0.f, 8.f, "%.1f texels");
			ImGui::SetItemTooltip("Raise it if surfaces show stripes of their own shadow (acne); lower it\nif shadows float off the feet.");
			ImGui::TextDisabled("Debug view (L) > Shadow cascades colours each cascade.");
			ImGui::EndDisabled();
			shadows.Validate();
		}
		if (ImGui::CollapsingHeader("Lighting"))
		{
			editor::ColorEditLinear("Root colour", s.RootColor);
			editor::ColorEditLinear("Tip colour", s.TipColor);
			editor::ColorEditLinear("Ground colour", s.GroundColor);
			ImGui::SliderFloat("Root darkening", &s.RootDarkening, 0.f, 1.f);
			ImGui::SliderFloat("Translucency", &s.Translucency, 0.f, 2.f);
			ImGui::SliderFloat("Specular", &s.SpecularStrength, 0.f, 1.f);
			ImGui::SliderFloat("Glossiness", &s.Glossiness, 1.f, 128.f, "%.0f", ImGuiSliderFlags_Logarithmic);
			ImGui::Checkbox("Far sun lighting", &s.FarSunLighting);
			ImGui::SetItemTooltip("Far grass, seen at a low angle, glows when you look towards the sun\nand brightens around the point opposite the sun (sun behind you).");
			ImGui::BeginDisabled(!s.FarSunLighting);
			ImGui::SliderFloat("Sheen (towards the sun)", &s.SheenStrength, 0.f, 2.f);
			ImGui::SliderFloat("Hotspot (sun behind)", &s.HotspotStrength, 0.f, 2.f);
			ImGui::EndDisabled();
		}
		if (ImGui::CollapsingHeader("Endless field"))
		{
			ImGui::Checkbox("Endless (the grid follows the camera)", &s.Endless);
			ImGui::SetItemTooltip("ENDLESS mode switches it on by itself while a run is going.\nThe grid covers %.0f m around the camera (layout, set at start-up).", s.EndlessRadius / 100.f);
			ImGui::TextDisabled("Grid now: %s", grass.IsEndlessActive() ? "endless, around the camera" : "the pitch");
			ImGui::SliderFloat("Dead grass fade (cm)", &s.DeadZoneFade, 10.f, 1000.f, "%.0f");
			editor::ColorEditLinear("Dead grass colour", s.DeadColor);
		}
		if (ImGui::CollapsingHeader("Memory: footprints and tracks"))
		{
			if (!grass.IsMemoryAvailable())
			{
				ImGui::TextColored(ImVec4(1.f, 0.5f, 0.4f, 1.f), "Not available on this GPU (no typed UAV loads of RGBA16F).");
			}
			ImGui::Checkbox("Memory on", &s.MemoryEnabled);
			ImGui::SetItemTooltip("A %u x %u ring-buffer texture of %.0f cm texels around the player (%.0f m).",
				s.MemoryResolution, s.MemoryResolution, s.MemoryTexelSize, s.GetMemoryWorldSize() / 100.f);
			ImGui::SliderFloat("Press recovery (s)", &s.PressRecoveryTime, 0.1f, 30.f, "%.1f", ImGuiSliderFlags_Logarithmic);
			ImGui::SliderFloat("Ball wear per metre", &s.WearPerMetre, 0.f, 2.f);
			ImGui::SliderFloat("Wear per footprint", &s.FootprintWear, 0.f, 0.3f);
			ImGui::SliderFloat("Worn height", &s.WornHeightScale, 0.1f, 1.f);
			ImGui::SliderFloat("Pressed tilt", &s.PressTilt, 0.f, 0.97f);
			editor::ColorEditLinear("Worn colour", s.WornColor);
			if (ImGui::Button("Clear memory"))
			{
				grass.RequestMemoryClear();
			}
		}
		if (ImGui::CollapsingHeader("Level of detail", ImGuiTreeNodeFlags_DefaultOpen))
		{
			int lodCount = (int)s.GetLodCount();
			if (ImGui::SliderInt("LOD count", &lodCount, 1, (int)s.GetMaxLodCount()))
			{
				s.NumLods = (uint32_t)lodCount;
			}
			ImGui::SetItemTooltip("LOD 0 has every blade; each further LOD keeps a quarter of them.\nThe last LOD reaches to the max draw distance.");
			ImGui::SliderFloat("LOD 0 distance (cm)", &s.Lod0Distance, 100.f, 2000.f, "%.0f");
			ImGui::SetItemTooltip("Full density up to here; each LOD after it starts at twice the distance.\nThe blade count grows with the square of this.");
			ImGui::SliderFloat("Max draw distance (cm)", &s.MaxDrawDistance, 1000.f, 20000.f, "%.0f");
			ImGui::SliderFloat("Width per LOD", &s.WidthLodScale, 0.f, 2.f);
			ImGui::SliderFloat("Near detail LOD", &s.NearDetailLod, 0.f, (float)s.GetLodCount());
			ImGui::SetItemTooltip("Blades below this continuous LOD get the 15-vertex shape, the rest 7 vertices.");

			// Where each LOD begins: LOD k covers continuous LOD k .. k + 1, i.e. from Lod0Distance * 2^k
			// (LOD 0 from the camera) to twice that.
			const GrassRenderer::Stats& stats = grass.GetStats();
			if (ImGui::BeginTable("lods", 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
			{
				ImGui::TableSetupColumn("LOD");
				ImGui::TableSetupColumn("from");
				ImGui::TableSetupColumn("blades / tile");
				ImGui::TableSetupColumn("tiles now");
				ImGui::TableHeadersRow();
				for (uint32_t lod = 0; lod < s.GetLodCount(); ++lod)
				{
					const float start = (lod == 0) ? 0.f : s.Lod0Distance * (float)(1u << lod);
					const uint32_t perSide = std::max(s.BladesPerTileSide >> lod, 1u);
					const bool reached = start < s.MaxDrawDistance;
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::Text("%u", lod);
					ImGui::TableNextColumn();
					if (reached)
					{
						ImGui::Text("%.1f m", start / 100.f);
					}
					else
					{
						ImGui::TextDisabled("%.0f m (past max)", start / 100.f);
					}
					ImGui::TableNextColumn();
					ImGui::Text("%u", perSide * perSide);
					ImGui::TableNextColumn();
					ImGui::Text("%u", stats.TilesPerLod[lod]);
				}
				ImGui::EndTable();
			}
		}

		ImGui::Spacing();
		if (ImGui::Button("Reset grass to defaults"))
		{
			// The defaults have the same layout as the buffers were created with, so this is safe.
			s = GrassSettings{};
		}

		ImGui::End();
	}

	void Editor::DrawAudioPanel()
	{
		ImGui::SetNextWindowSize(ImVec2(330.f, 0.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Audio", &m_ShowAudio))
		{
			ImGui::End();
			return;
		}
		AudioSystem* audio = m_Context.Audio;
		if (audio == nullptr || !audio->IsReady())
		{
			ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "No audio device: the game runs silent.");
			ImGui::End();
			return;
		}

		ImGui::Checkbox("Mute", &audio->Muted);
		ImGui::SliderFloat("Master", &audio->MasterVolume, 0.f, 1.f, "%.2f");
		ImGui::SliderFloat("Effects", &audio->BusVolume[(size_t)SoundBus::Effects], 0.f, 1.f, "%.2f");
		ImGui::SliderFloat("Ambience", &audio->BusVolume[(size_t)SoundBus::Ambience], 0.f, 1.f, "%.2f");
		ImGui::SliderFloat("UI", &audio->BusVolume[(size_t)SoundBus::Ui], 0.f, 1.f, "%.2f");
		ImGui::Separator();
		ImGui::Text("Voices playing  %d / %d", audio->GetBusyVoiceCount(), AudioSystem::kVoiceCount);
		ImGui::Text("Skipped (spam rules)  %d", audio->GetSkippedCount());
		ImGui::Text("Output channels  %u", audio->GetOutputChannels());

		if (ImGui::TreeNode("Sounds"))
		{
			// A .wav of that name in assets/sounds/ replaces the built-in placeholder (read at start-up).
			const SoundBank& bank = audio->GetBank();
			const char* busNames[] = { "Effects", "Ambience", "UI" };
			for (size_t i = 0; i < bank.GetCount(); ++i)
			{
				const SoundDesc& desc = bank.GetDesc((SoundId)i);
				const SoundClip& clip = bank.Get((SoundId)i);
				ImGui::Text("%-14s %-8s %5.2f s  %s%s", desc.FileName.c_str(), busNames[(size_t)desc.Bus],
					(float)clip.Samples.size() / (float)SoundBank::kSampleRate, clip.FromFile ? "file" : "built-in", desc.Loop ? ", loop" : "");
			}
			ImGui::TextDisabled("Put <name>.wav in assets/sounds/ to replace one.");
			ImGui::TreePop();
		}
		ImGui::End();
	}

	// ---------------------------------------------------------------------------------------------
	// AI debugger, jobs, debug overlay
	// ---------------------------------------------------------------------------------------------

	namespace
	{
		/** Every agent in the scene, with the object it belongs to. */
		struct AgentRef
		{
			const GameObject* Object;
			const ai::Agent* Agent;
		};

		std::vector<AgentRef> FindAgents(const Scene& scene)
		{
			std::vector<AgentRef> agents;
			for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
			{
				if (!object->IsActive())
				{
					continue;
				}
				for (const std::unique_ptr<Component>& component : object->GetComponents())
				{
					const ai::AgentOwner* owner = dynamic_cast<const ai::AgentOwner*>(component.get());
					const ai::Agent* agent = owner != nullptr ? owner->GetAiAgent() : nullptr;
					if (agent != nullptr && agent->GetTree() != nullptr)
					{
						agents.push_back({ object.get(), agent });
					}
				}
			}
			return agents;
		}

		const char* GetNodeGlyph(ai::NodeKind kind)
		{
			switch (kind)
			{
			case ai::NodeKind::Selector: return "?";
			case ai::NodeKind::Sequence: return "->";
			case ai::NodeKind::Parallel: return "||";
			case ai::NodeKind::If: return "if";
			case ai::NodeKind::Inverter: return "not";
			case ai::NodeKind::Succeeder: return "ok";
			case ai::NodeKind::Cooldown: return "cd";
			case ai::NodeKind::Condition: return "c";
			case ai::NodeKind::Action: return "a";
			}
			return "";
		}

		/** The action the agent is running now (the deepest running Action), or null. */
		const char* GetRunningAction(const ai::Agent& agent)
		{
			const std::vector<ai::Node>& nodes = agent.GetTree()->GetNodes();
			const std::vector<ai::NodeState>& states = agent.GetNodeStates();
			const char* running = nullptr;
			for (size_t i = 0; i < nodes.size() && i < states.size(); ++i)
			{
				if (nodes[i].Kind == ai::NodeKind::Action && states[i].Running && states[i].LastTickFrame == agent.GetThinkCount())
				{
					running = nodes[i].Name.c_str();
				}
			}
			return running;
		}

		/** The AI debugger's order to it, in a few words. */
		std::string GetOrderText(const ai::DebugOrder& order)
		{
			if (order.What != ai::DebugOrder::Kind::Run)
			{
				return order.What == ai::DebugOrder::Kind::Stop ? "told to stop" : "";
			}
			char text[48];
			std::snprintf(text, sizeof(text), "told to run, %.0f cm/s", order.Speed);
			return text;
		}

		XMFLOAT3 OnGround(const XMFLOAT3& p)
		{
			return { p.x, p.y, 2.f };
		}

		XMFLOAT3 OnGround(const XMFLOAT2& p)
		{
			return { p.x, p.y, 2.f };
		}

		/** What the game left on an agent's blackboard for the debugger (its Debug. keys), if anything. */
		bool BoardPoint(const ai::Agent& agent, const char* key, XMFLOAT2& out)
		{
			if (!agent.Board.Has(key))
			{
				return false;
			}
			out = agent.Board.Get<XMFLOAT2>(key);
			return true;
		}

		/**
		 * Where the agent will be in seconds, roughly: from its velocity, accelerating towards its
		 * MoveTarget at up to its MoveSpeed (or as fast as it is going), braking to stop on it; with no
		 * target, slowing to a stop. The bots' own steering, in short (not the avoiding of others).
		 */
		XMFLOAT2 PredictPosition(const ai::Agent& agent, const XMFLOAT2& position, const XMFLOAT2& velocity, float seconds)
		{
			constexpr float kAcceleration = 1200.f;
			constexpr float kBraking = 1400.f;
			constexpr float kStep = 1.f / 60.f;
			XMFLOAT2 target;
			const bool hasTarget = BoardPoint(agent, "MoveTarget", target);
			const float speed = std::max(agent.Board.Get<float>("MoveSpeed", 0.f), std::hypot(velocity.x, velocity.y));
			XMFLOAT2 p = position;
			XMFLOAT2 v = velocity;
			for (float t = 0.f; t < seconds; t += kStep)
			{
				XMFLOAT2 want = { 0.f, 0.f };
				if (hasTarget)
				{
					const float dx = target.x - p.x;
					const float dy = target.y - p.y;
					const float distance = std::hypot(dx, dy);
					if (distance > 25.f)
					{
						const float wanted = std::min(speed, std::sqrt(2.f * 0.8f * kAcceleration * (distance - 25.f)));
						want = { dx / distance * wanted, dy / distance * wanted };
					}
				}
				const float limit = ((want.x != 0.f || want.y != 0.f) ? kAcceleration : kBraking) * kStep;
				float ax = want.x - v.x;
				float ay = want.y - v.y;
				const float change = std::hypot(ax, ay);
				if (change > limit)
				{
					ax *= limit / change;
					ay *= limit / change;
				}
				v = { v.x + ax, v.y + ay };
				p = { p.x + v.x * kStep, p.y + v.y * kStep };
			}
			return p;
		}

		/** The colour of a team part (Debug.TeamState): marking, covering, switched, attacking, crossing, cutting. */
		uint32_t TeamStateColor(int state)
		{
			switch (state)
			{
			case 1: return DebugDraw::kCyan;
			case 2: return DebugDraw::kMagenta;
			case 3: return DebugDraw::kRed;
			case 4: return DebugDraw::kBlue;
			case 5: return DebugDraw::kOrange;
			default: return 0xC0FFFFFF;
			}
		}
	}

	Editor::AiView& Editor::GetAiView(const std::string& tree)
	{
		auto found = m_AiViews.find(tree);
		if (found == m_AiViews.end())
		{
			// First time: team-mates without the cone (they see wide), opponents with it.
			AiView view;
			const bool mates = tree.find("mate") != std::string::npos || tree.find("Friend") != std::string::npos;
			view.Cone = !mates;
			found = m_AiViews.emplace(tree, view).first;
		}
		return found->second;
	}

	void Editor::DrawAiPanel()
	{
		ImGui::SetNextWindowSize(ImVec2(420.f, 560.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("AI debugger", &m_ShowAi))
		{
			ImGui::End();
			return;
		}

		ImGui::Checkbox("Show in 3D (F3)", &m_AiDraw);
		ImGui::SameLine();
		ImGui::Checkbox("Cones at real length", &m_AiConesFullLength);
		ImGui::SetItemTooltip("Every cone as long as the bot can see (AI Manager > Levels > Vision range).\nOff: only the selected bot's; the others 9 m, so a pitch full of cones stays readable.");

		const std::vector<AgentRef> agents = FindAgents(*m_Context.SceneToEdit);

		// ---- What to draw, per tree (Opponent, Team-mate, Chaser) ----
		{
			std::map<std::string, int> counts;
			std::map<std::string, std::pair<bool, bool>> hasGuesses;	// the game left: his man's guess / a marker
			for (const AgentRef& ref : agents)
			{
				const std::string& tree = ref.Agent->GetTree()->GetName();
				++counts[tree];
				std::pair<bool, bool>& has = hasGuesses[tree];
				has.first |= ref.Agent->Board.Has("Debug.GuessPlayer");
				has.second |= ref.Agent->Board.Has("Debug.Marker");
			}
			ImGui::TextDisabled("Per tree: tick \"all\" to draw every one of them (off: only the selected one).");
			for (const auto& [tree, count] : counts)
			{
				AiView& view = GetAiView(tree);
				ImGui::PushID(tree.c_str());
				ImGui::Checkbox("##all", &view.ShowAll);
				ImGui::SetItemTooltip("Draw every %s (%d). Off: only the selected one.", tree.c_str(), count);
				ImGui::SameLine();
				if (ImGui::TreeNode("##view", "All %s (%d)", tree.c_str(), count))
				{
					const bool guesses = hasGuesses[tree].first;
					const bool marker = hasGuesses[tree].second;
					ImGui::Checkbox("Vision cone", &view.Cone);
					ImGui::SameLine();
					ImGui::Checkbox("Current action", &view.Action);
					ImGui::SameLine();
					ImGui::Checkbox("Team action", &view.Team);
					ImGui::SetItemTooltip("Its part in the team, under its action: marking whom, covering a gap, switched marks,\nthe team's attacker or stood down; crossing, cutting. A line to its man (opponents) in the\nsame colour: white marking, cyan covering, magenta just switched, red attacking / stood down,\nblue crossing, orange cutting.");
					if (guesses)
					{
						ImGui::Checkbox("Guess of its man", &view.GuessMan);
						ImGui::SetItemTooltip("Where it believes the man it marks is (magenta, \"man?\"), joined to where he really is.");
						ImGui::SameLine();
						ImGui::Checkbox("Guess of the player", &view.GuessPlayer);
						ImGui::SetItemTooltip("Where it believes the player is (orange, \"player?\").");
					}
					if (marker)
					{
						ImGui::Checkbox("Its marker", &view.Marker);
						ImGui::SetItemTooltip("A line to the opponent marking it: red while he is looking at it, grey while he looks away\n(when a cut can start).");
					}
					ImGui::Checkbox("Where it is going", &view.Going);
					ImGui::SetItemTooltip("Its move target (cyan dot and line), and where it will be in the time below (white ring),\nfrom its speed and its target (its avoiding of others not included).");
					ImGui::SameLine();
					ImGui::SetNextItemWidth(110.f);
					ImGui::SliderFloat("in (s)", &view.PredictSeconds, 0.05f, 3.f, "%.2f");
					ImGui::Checkbox("Beliefs and memory", &view.Beliefs);
					ImGui::SetItemTooltip("Where it thinks the others are (circles), joined to where they really are. Green: in view;\norange: remembered. The selected one also its memory (a sighting every 0.1 s) and its guesses.");
					ImGui::SameLine();
					ImGui::Checkbox("Blackboard points", &view.Blackboard);
					ImGui::SetItemTooltip("Every point on the selected one's blackboard, by name.");
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
		}
		if (agents.empty())
		{
			ImGui::Separator();
			ImGui::TextDisabled("No agents. They exist in play mode (press Play).");
			ImGui::End();
			return;
		}

		// ---- The list: pick one (it becomes the editor's selection) ----
		const AgentRef* selected = nullptr;
		if (ImGui::BeginTable("##agents", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.f, 170.f)))
		{
			ImGui::TableSetupColumn("Agent");
			ImGui::TableSetupColumn("Tree");
			ImGui::TableSetupColumn("Doing");
			ImGui::TableSetupColumn("In the team");
			ImGui::TableHeadersRow();
			for (const AgentRef& agent : agents)
			{
				const bool isSelected = agent.Object->GetId() == m_Selection;
				if (isSelected)
				{
					selected = &agent;
				}
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::PushID((int)agent.Object->GetId());
				if (ImGui::Selectable(agent.Object->GetName().c_str(), isSelected, ImGuiSelectableFlags_SpanAllColumns))
				{
					m_Selection = agent.Object->GetId();
				}
				ImGui::PopID();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(agent.Agent->GetTree()->GetName().c_str());
				ImGui::TableNextColumn();
				const char* action = GetRunningAction(*agent.Agent);
				if (agent.Agent->Order.IsSet())
				{
					ImGui::TextColored(ImVec4(1.f, 0.75f, 0.3f, 1.f), "%s", GetOrderText(agent.Agent->Order).c_str());
				}
				else
				{
					ImGui::TextUnformatted(action != nullptr ? action : "-");
				}
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(agent.Agent->DebugNote.empty() ? "-" : agent.Agent->DebugNote.c_str());
			}
			ImGui::EndTable();
		}

		DrawAiOrders();

		if (selected == nullptr)
		{
			ImGui::TextDisabled("Select an agent to see its tree, blackboard and beliefs.");
			ImGui::End();
			return;
		}
		const ai::Agent& agent = *selected->Agent;

		// ---- The tree, as it ran in the last think ----
		if (ImGui::CollapsingHeader("Behaviour tree", ImGuiTreeNodeFlags_DefaultOpen))
		{
			ImGui::TextDisabled("think #%u. Lit: ticked in the last think. Yellow running, green success, red failure.", agent.GetThinkCount());
			const std::vector<ai::Node>& nodes = agent.GetTree()->GetNodes();
			const std::vector<ai::NodeState>& states = agent.GetNodeStates();
			for (size_t i = 0; i < nodes.size() && i < states.size(); ++i)
			{
				const ai::Node& node = nodes[i];
				const ai::NodeState& state = states[i];
				const bool ticked = state.LastTickFrame == agent.GetThinkCount();
				ImVec4 color(0.45f, 0.45f, 0.45f, 1.f);
				if (ticked)
				{
					color = state.LastStatus == ai::Status::Running ? ImVec4(1.f, 0.85f, 0.25f, 1.f)
						: state.LastStatus == ai::Status::Success ? ImVec4(0.4f, 0.95f, 0.45f, 1.f) : ImVec4(1.f, 0.4f, 0.35f, 1.f);
				}
				ImGui::Indent(14.f * (float)node.Depth + 1.f);
				ImGui::TextColored(color, "%-3s %s", GetNodeGlyph(node.Kind), node.Name.c_str());
				ImGui::Unindent(14.f * (float)node.Depth + 1.f);
			}
		}

		// ---- Blackboard ----
		if (ImGui::CollapsingHeader("Blackboard", ImGuiTreeNodeFlags_DefaultOpen))
		{
			if (ImGui::BeginTable("##blackboard", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV))
			{
				for (const ai::Blackboard::Entry& entry : agent.Board.GetEntries())
				{
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(entry.Key.c_str());
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(ai::Blackboard::ToString(entry.Value).c_str());
				}
				ImGui::EndTable();
			}
		}

		// ---- Senses ----
		if (ImGui::CollapsingHeader("Perception", ImGuiTreeNodeFlags_DefaultOpen))
		{
			const ai::PerceptionSettings& senses = agent.Senses.Settings;
			ImGui::Text("Vision +-%.0f deg, %.0f m; senses anything within %.1f m; reaction %.2f s",
				senses.VisionHalfAngle, senses.VisionRange / 100.f, senses.NearSenseRadius / 100.f, senses.ReactionTime);
			if (senses.PredictFor > 0.f)
			{
				ImGui::Text("Memory: a sighting every %.2f s while in view; direction from the last %.1f s; guesses up to %.2f s ahead",
					senses.TrailInterval, senses.TrailWindow, senses.PredictFor);
			}
			else
			{
				ImGui::Text("Memory: a sighting every %.2f s while in view; no guessing ahead (acts on where it last saw things)", senses.TrailInterval);
			}
			const double now = agent.GetLastThinkTime();
			if (ImGui::BeginTable("##known", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit))
			{
				ImGui::TableSetupColumn("Knows about");
				ImGui::TableSetupColumn("In view");
				ImGui::TableSetupColumn("Seen moving");
				ImGui::TableSetupColumn("Last seen off by");
				ImGui::TableSetupColumn("Guess off by");
				ImGui::TableSetupColumn("Unsure");
				ImGui::TableSetupColumn("Found again");
				ImGui::TableHeadersRow();
				for (const ai::KnownStimulus& known : agent.Senses.GetKnown())
				{
					const GameObject* object = m_Context.SceneToEdit->Find(known.Id);
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(object != nullptr ? object->GetName().c_str() : "(gone)");
					ImGui::TableNextColumn();
					if (known.Visible)
					{
						ImGui::TextUnformatted("yes");
					}
					else
					{
						ImGui::Text("%.1f s ago", now - known.LastSeenTime);
					}
					ImGui::TableNextColumn();
					XMFLOAT3 velocity;
					int samples = 0;
					if (agent.Senses.EstimateVelocity(known.Id, velocity, &samples))
					{
						ImGui::Text("%.1f m/s (%d)", std::hypot(velocity.x, velocity.y) / 100.f, samples);
					}
					else
					{
						ImGui::TextDisabled("- (%d)", samples);
					}
					ImGui::SetItemTooltip("Speed read from the remembered sightings (how many in brackets). Fewer than two: no direction yet.");
					const XMFLOAT3 guess = agent.Senses.Guess(known.Id, now);
					ImGui::TableNextColumn();
					if (object != nullptr)
					{
						const XMFLOAT3& truth = object->GetTransform().Position;
						ImGui::Text("%.1f m", std::hypot(truth.x - known.Position.x, truth.y - known.Position.y) / 100.f);
						ImGui::TableNextColumn();
						ImGui::Text("%.1f m", std::hypot(truth.x - guess.x, truth.y - guess.y) / 100.f);
					}
					else
					{
						ImGui::TableNextColumn();
					}
					ImGui::TableNextColumn();
					ImGui::Text("%.1f m", std::min(agent.Senses.GetUncertainty(known.Id, now), 99999.f) / 100.f);
					ImGui::SetItemTooltip("How far it could have gone since last seen, at the speed it was seen going.");
					ImGui::TableNextColumn();
					if (known.GuessWasOff >= 0.f)
					{
						ImGui::Text("guess %.1f m / last seen %.1f m", known.GuessWasOff / 100.f, known.LastSeenWasOff / 100.f);
						ImGui::SetItemTooltip("The last time it came back into view after being lost: how far off the guess was,\nand how far off \"where it was last seen\" was (the old way). Smaller guess = memory helped.");
					}
					else
					{
						ImGui::TextDisabled("-");
					}
				}
				ImGui::EndTable();
			}
		}
		ImGui::End();
	}

	void Editor::DrawAiOrders()
	{
		if (!ImGui::CollapsingHeader("Orders (to test the others)", ImGuiTreeNodeFlags_DefaultOpen))
		{
			return;
		}
		// The agents again, to change them this time.
		struct Target
		{
			GameObject::Id Id;
			ai::Agent* Agent;
		};
		std::vector<Target> all;
		const ai::Agent* selected = nullptr;
		for (const std::unique_ptr<GameObject>& object : m_Context.SceneToEdit->GetObjects())
		{
			for (const std::unique_ptr<Component>& component : object->GetComponents())
			{
				ai::AgentOwner* owner = object->IsActive() ? dynamic_cast<ai::AgentOwner*>(component.get()) : nullptr;
				ai::Agent* agent = owner != nullptr ? owner->GetAiAgent() : nullptr;
				if (agent != nullptr && agent->GetTree() != nullptr)
				{
					all.push_back({ object->GetId(), agent });
					selected = object->GetId() == m_Selection ? agent : selected;
				}
			}
		}
		ImGui::TextDisabled("Only the legs obey: they go on looking and thinking. Until released.");
		ImGui::TextUnformatted("To");
		ImGui::SameLine();
		const auto to = [this](const char* label, AiOrderTo who)
		{
			if (ImGui::RadioButton(label, m_AiOrderTo == who))
			{
				m_AiOrderTo = who;
			}
		};
		to("the selected one", AiOrderTo::Selected);
		ImGui::SameLine();
		to("all with its tree", AiOrderTo::ItsTree);
		ImGui::SetItemTooltip("All the team-mates, or all the opponents: whichever the selected one is.");
		ImGui::SameLine();
		to("everyone", AiOrderTo::Everyone);

		const auto give = [&](const ai::DebugOrder& order)
		{
			for (const Target& target : all)
			{
				const bool his = m_AiOrderTo == AiOrderTo::Everyone || (m_AiOrderTo == AiOrderTo::Selected && target.Id == m_Selection)
					|| (m_AiOrderTo == AiOrderTo::ItsTree && selected != nullptr && target.Agent->GetTree() == selected->GetTree());
				if (his)
				{
					target.Agent->Order = order;
				}
			}
		};
		ImGui::BeginDisabled(m_AiOrderTo != AiOrderTo::Everyone && selected == nullptr);

		// A pad of arrows round STOP: the way they point is the way he runs on the screen now (up: away from
		// the camera). He keeps to that direction on the pitch when the camera turns.
		const float size = ImGui::GetFrameHeight() * 1.7f;
		const float cameraYaw = m_Context.ViewCamera->GetYaw();
		ImGui::BeginGroup();
		for (int row = 0; row < 3; ++row)
		{
			for (int column = 0; column < 3; ++column)
			{
				if (column > 0)
				{
					ImGui::SameLine(0.f, 3.f);
				}
				ImGui::PushID(row * 3 + column);
				const float right = (float)(column - 1);
				const float up = (float)(1 - row);
				if (row == 1 && column == 1)
				{
					if (ImGui::Button("Stop", ImVec2(size, size)))
					{
						ai::DebugOrder order;
						order.What = ai::DebugOrder::Kind::Stop;
						give(order);
					}
					ImGui::SetItemTooltip("Stands where he is.");
				}
				else
				{
					if (ImGui::Button("##run", ImVec2(size, size)))
					{
						const float yaw = cameraYaw + std::atan2(right, up);
						ai::DebugOrder order;
						order.What = ai::DebugOrder::Kind::Run;
						order.Direction = { std::cos(yaw), std::sin(yaw) };
						order.Speed = m_AiOrderSpeed;
						give(order);
					}
					ImGui::SetItemTooltip("Runs this way, as you see it now, at the speed set here, to the edge of the pitch.");
					// The arrow.
					const ImVec2 low = ImGui::GetItemRectMin();
					const ImVec2 high = ImGui::GetItemRectMax();
					const ImVec2 middle((low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f);
					const float length = std::sqrt(right * right + up * up);
					const ImVec2 way(right / length, -up / length);
					const float reach = size * 0.28f;
					const ImVec2 tip(middle.x + way.x * reach, middle.y + way.y * reach);
					const ImVec2 back(middle.x - way.x * reach * 0.5f, middle.y - way.y * reach * 0.5f);
					const ImVec2 side(-way.y * reach * 0.7f, way.x * reach * 0.7f);
					ImGui::GetWindowDrawList()->AddTriangleFilled(tip, ImVec2(back.x + side.x, back.y + side.y), ImVec2(back.x - side.x, back.y - side.y),
						ImGui::GetColorU32(ImGuiCol_Text));
				}
				ImGui::PopID();
			}
		}
		ImGui::EndGroup();

		ImGui::SameLine(0.f, 14.f);
		ImGui::BeginGroup();
		ImGui::SetNextItemWidth(150.f);
		if (ImGui::DragFloat("Speed", &m_AiOrderSpeed, 5.f, 0.f, 1200.f, "%.0f cm/s", ImGuiSliderFlags_AlwaysClamp))
		{
			// Those running on an order keep to it at the new speed.
			for (const Target& target : all)
			{
				target.Agent->Order.Speed = m_AiOrderSpeed;
			}
		}
		if (ImGui::Button("Release"))
		{
			give(ai::DebugOrder());
		}
		ImGui::SetItemTooltip("Back to moving as its tree wants.");
		ImGui::EndDisabled();
		int ordered = 0;
		for (const Target& target : all)
		{
			ordered += target.Agent->Order.IsSet() ? 1 : 0;
		}
		ImGui::BeginDisabled(ordered == 0);
		if (ImGui::Button("Release everyone"))
		{
			for (const Target& target : all)
			{
				target.Agent->Order = ai::DebugOrder();
			}
		}
		ImGui::EndDisabled();
		if (ordered > 0)
		{
			ImGui::TextColored(ImVec4(1.f, 0.75f, 0.3f, 1.f), "%d on an order", ordered);
		}
		ImGui::EndGroup();
	}

	void Editor::AddAiDebugShapes()
	{
		DebugDraw& draw = DebugDraw::Get();
		for (const AgentRef& ref : FindAgents(*m_Context.SceneToEdit))
		{
			const ai::Agent& agent = *ref.Agent;
			const AiView& view = GetAiView(agent.GetTree()->GetName());
			const bool isSelected = ref.Object->GetId() == m_Selection;

			// Its velocity, from where it was at its last think (game time: still while paused).
			const XMFLOAT3& position = ref.Object->GetTransform().Position;
			AiMotion& motion = m_AiMotion[ref.Object->GetId()];
			const double thinkTime = agent.GetLastThinkTime();
			if (thinkTime != motion.Time)
			{
				const double dt = thinkTime - motion.Time;
				motion.Velocity = motion.Time >= 0.0 && dt > 0.0 && dt < 0.5
					? XMFLOAT2{ (float)((position.x - motion.Position.x) / dt), (float)((position.y - motion.Position.y) / dt) }
					: XMFLOAT2{ 0.f, 0.f };
				motion.Position = position;
				motion.Time = thinkTime;
			}

			if (!view.ShowAll && !isSelected)
			{
				continue;
			}
			const ai::Perception& senses = agent.Senses;
			const XMFLOAT3 eye = OnGround(senses.GetEye());
			const XMFLOAT3 feet = OnGround(position);

			if (view.Cone)
			{
				// At its real range; or (real length off) only the selected bot's, the others short, so a
				// pitch full of cones stays readable (the real range is in the panel).
				const float range = isSelected || m_AiConesFullLength ? senses.Settings.VisionRange : std::min(senses.Settings.VisionRange, 900.f);
				draw.AddCone(eye, senses.GetLookYaw(), senses.Settings.VisionHalfAngle, range, isSelected ? DebugDraw::kYellow : DebugDraw::kGrey, isSelected ? 2.f : 1.f);
				draw.AddCircle(eye, senses.Settings.NearSenseRadius, isSelected ? DebugDraw::kYellow : DebugDraw::kGrey, 20, 1.f);
			}

			// Over its head: the action, and under it its part in the team.
			std::string label;
			if (view.Action)
			{
				const char* action = GetRunningAction(agent);
				label = action != nullptr ? action : "-";
			}
			if (agent.Order.IsSet())
			{
				label += (label.empty() ? "" : "\n") + GetOrderText(agent.Order);
			}
			const int teamState = agent.Board.Get<int>("Debug.TeamState", 0);
			if (view.Team && !agent.DebugNote.empty())
			{
				label += (label.empty() ? "" : "\n") + agent.DebugNote;
			}
			if (!label.empty())
			{
				draw.AddText({ position.x, position.y, 215.f }, label, isSelected ? DebugDraw::kYellow : (view.Team && teamState != 0 ? TeamStateColor(teamState) : DebugDraw::kWhite));
			}
			XMFLOAT2 point;
			if (view.Team && BoardPoint(agent, "Debug.Man", point))
			{
				draw.AddLine(feet, OnGround(point), TeamStateColor(teamState), teamState != 0 ? 2.f : 1.f);
			}
			if (view.Team && BoardPoint(agent, "Debug.Man2", point))
			{
				draw.AddLine(feet, OnGround(point), TeamStateColor(teamState), 1.f);	// he has two: the one he leans off
			}

			if (view.GuessMan && BoardPoint(agent, "Debug.GuessMan", point))
			{
				draw.AddCircle(OnGround(point), 35.f, DebugDraw::kMagenta, 14, 2.f);
				draw.AddText(OnGround(point), "man?", DebugDraw::kMagenta);
				XMFLOAT2 man;
				if (BoardPoint(agent, "Debug.Man", man))
				{
					draw.AddLine(OnGround(point), OnGround(man), 0x80F060F0, 1.f);
				}
			}
			if (view.GuessPlayer && BoardPoint(agent, "Debug.GuessPlayer", point))
			{
				draw.AddCircle(OnGround(point), 40.f, DebugDraw::kOrange, 14, 2.f);
				draw.AddText(OnGround(point), "player?", DebugDraw::kOrange);
				draw.AddLine(feet, OnGround(point), 0x602090FF, 1.f);
			}
			if (view.Marker && BoardPoint(agent, "Debug.Marker", point))
			{
				const bool watching = agent.Board.Get<bool>("Debug.MarkerWatching");
				draw.AddLine(feet, OnGround(point), watching ? DebugDraw::kRed : DebugDraw::kGrey, watching ? 2.f : 1.f);
			}

			if (view.Going)
			{
				if (BoardPoint(agent, "MoveTarget", point))
				{
					draw.AddLine(feet, OnGround(point), 0xA0F0E040, 1.f);
					draw.AddPoint(OnGround(point), 22.f, DebugDraw::kCyan);
				}
				const XMFLOAT2 ahead = PredictPosition(agent, { position.x, position.y }, motion.Velocity, view.PredictSeconds);
				if (std::hypot(ahead.x - position.x, ahead.y - position.y) > 10.f)
				{
					draw.AddLine(feet, OnGround(ahead), 0x90FFFFFF, 1.f);
					draw.AddCircle(OnGround(ahead), 28.f, DebugDraw::kWhite, 12, 1.5f);
					if (isSelected)
					{
						char text[32];
						std::snprintf(text, sizeof(text), "in %.2f s", view.PredictSeconds);
						draw.AddText(OnGround(ahead), text, DebugDraw::kWhite);
					}
				}
			}

			if (view.Beliefs)
			{
				for (const ai::KnownStimulus& known : senses.GetKnown())
				{
					const GameObject* object = m_Context.SceneToEdit->Find(known.Id);
					const uint32_t color = known.Visible ? DebugDraw::kGreen : DebugDraw::kOrange;
					const XMFLOAT3 belief = OnGround(known.Position);
					// Only the selected agent shows all of its beliefs; the others only the stale ones.
					if (!isSelected && known.Visible)
					{
						continue;
					}
					draw.AddCircle(belief, 35.f, color, 12, isSelected ? 2.f : 1.f);
					if (object != nullptr)
					{
						draw.AddLine(belief, OnGround(object->GetTransform().Position), color, 1.f);
					}
					if (!isSelected)
					{
						continue;
					}
					// The memory: its sightings, older ones fainter, joined up.
					for (int i = 0; i < known.TrailCount; ++i)
					{
						const XMFLOAT3 sighting = OnGround(known.Trail[(size_t)i].Position);
						const uint32_t alpha = (uint32_t)(80 + 175 * (i + 1) / known.TrailCount) << 24;
						draw.AddPoint(sighting, 14.f, (DebugDraw::kYellow & 0x00FFFFFF) | alpha);
						if (i > 0)
						{
							draw.AddLine(OnGround(known.Trail[(size_t)i - 1].Position), sighting, (DebugDraw::kYellow & 0x00FFFFFF) | alpha, 1.f);
						}
					}
					// The guess: where it thinks it has got to by now (only when it differs from last seen).
					const XMFLOAT3 guess = OnGround(senses.Guess(known.Id, agent.GetLastThinkTime()));
					if (std::hypot(guess.x - belief.x, guess.y - belief.y) > 5.f)
					{
						draw.AddLine(belief, guess, DebugDraw::kMagenta, 2.f);
						draw.AddCircle(guess, 30.f, DebugDraw::kMagenta, 12, 2.f);
						if (object != nullptr)
						{
							draw.AddLine(guess, OnGround(object->GetTransform().Position), 0x80F060F0, 1.f);
						}
						draw.AddText(guess, "guess", DebugDraw::kMagenta);
					}
				}
			}

			if (view.Blackboard && isSelected)
			{
				// Every point the agent has in mind, by name (not the debugger's own Debug. notes).
				for (const ai::Blackboard::Entry& entry : agent.Board.GetEntries())
				{
					if (entry.Key.rfind("Debug.", 0) == 0)
					{
						continue;
					}
					XMFLOAT3 at = {};
					if (const XMFLOAT2* p2 = std::get_if<XMFLOAT2>(&entry.Value))
					{
						at = { p2->x, p2->y, 2.f };
					}
					else if (const XMFLOAT3* p3 = std::get_if<XMFLOAT3>(&entry.Value))
					{
						at = OnGround(*p3);
					}
					else
					{
						continue;
					}
					draw.AddPoint(at, 25.f, DebugDraw::kCyan);
					draw.AddLine(eye, at, 0x60F0E040, 1.f);
					draw.AddText(at, entry.Key, DebugDraw::kCyan);
				}
			}
		}
	}

	void Editor::DrawDebugOverlay()
	{
		if (m_AiDraw)
		{
			AddAiDebugShapes();
		}
		const DebugDraw& draw = DebugDraw::Get();
		if (draw.GetLines().empty() && draw.GetLabels().empty())
		{
			return;
		}

		// Project each shape with the camera and draw it in 2D under the UI. A line that crosses the near
		// plane is cut there (in clip space, where that is a straight cut), so nothing behind the camera
		// is flipped onto the screen.
		const XMMATRIX viewProjection = m_Context.ViewCamera->GetViewProjection();
		const ImVec2 size = ImGui::GetIO().DisplaySize;
		ImDrawList* list = ImGui::GetBackgroundDrawList();
		const float nearW = 5.f;	// cm in front of the camera

		auto toClip = [&viewProjection](const XMFLOAT3& p)
		{
			XMFLOAT4 clip;
			XMStoreFloat4(&clip, XMVector4Transform(XMVectorSet(p.x, p.y, p.z, 1.f), viewProjection));
			return clip;
		};
		auto toScreen = [&size](const XMFLOAT4& clip)
		{
			return ImVec2((clip.x / clip.w * 0.5f + 0.5f) * size.x, (0.5f - clip.y / clip.w * 0.5f) * size.y);
		};

		for (const DebugDraw::Line& line : draw.GetLines())
		{
			XMFLOAT4 a = toClip(line.A);
			XMFLOAT4 b = toClip(line.B);
			if (a.w < nearW && b.w < nearW)
			{
				continue;
			}
			if (a.w < nearW || b.w < nearW)
			{
				const float t = (nearW - a.w) / (b.w - a.w);
				const XMFLOAT4 cut = { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, nearW };
				(a.w < nearW ? a : b) = cut;
			}
			list->AddLine(toScreen(a), toScreen(b), line.Color, line.Thickness);
		}
		for (const DebugDraw::Label& label : draw.GetLabels())
		{
			const XMFLOAT4 clip = toClip(label.Position);
			if (clip.w >= nearW)
			{
				const ImVec2 at = toScreen(clip);
				list->AddText(ImVec2(at.x + 1.f, at.y + 1.f), 0xC0000000, label.Text.c_str());
				list->AddText(at, label.Color, label.Text.c_str());
			}
		}
	}

	void Editor::DrawJobsPanel()
	{
		ImGui::SetNextWindowSize(ImVec2(520.f, 230.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Jobs", &m_ShowJobs))
		{
			ImGui::End();
			return;
		}
		const JobSystem* jobs = m_Context.Jobs;
		if (jobs == nullptr)
		{
			ImGui::TextDisabled("No job system.");
			ImGui::End();
			return;
		}

		const std::vector<JobSystem::Sample>& samples = jobs->GetLastFrameSamples();
		const uint32_t threads = jobs->GetWorkerCount() + 1;
		float lastEnd = 0.f;
		float busy = 0.f;
		for (const JobSystem::Sample& sample : samples)
		{
			lastEnd = std::max(lastEnd, sample.EndMs);
			busy += sample.EndMs - sample.StartMs;
		}
		ImGui::Text("%u worker threads + main   |   last frame: %zu jobs, %.3f ms of work   |   %llu jobs since start",
			jobs->GetWorkerCount(), samples.size(), busy, (unsigned long long)jobs->GetJobsRun());

		// One row per thread; each job a bar from its start to its end. The scale is the frame so far.
		const float span = std::max(lastEnd, 0.5f);
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float width = std::max(ImGui::GetContentRegionAvail().x - 70.f, 50.f);
		const float rowHeight = 18.f;
		ImDrawList* list = ImGui::GetWindowDrawList();
		for (uint32_t thread = 0; thread < threads; ++thread)
		{
			const float y = origin.y + (float)thread * rowHeight;
			list->AddText(ImVec2(origin.x, y + 2.f), 0xFFB0B0B0, thread == 0 ? "main" : ("worker " + std::to_string(thread)).c_str());
			list->AddRectFilled(ImVec2(origin.x + 70.f, y + 1.f), ImVec2(origin.x + 70.f + width, y + rowHeight - 1.f), 0x30FFFFFF);
		}
		for (const JobSystem::Sample& sample : samples)
		{
			const float y = origin.y + (float)sample.Thread * rowHeight;
			const float x0 = origin.x + 70.f + width * sample.StartMs / span;
			const float x1 = std::max(origin.x + 70.f + width * sample.EndMs / span, x0 + 2.f);
			const uint32_t hue = (uint32_t)std::hash<std::string>()(sample.Label);
			const ImU32 color = IM_COL32(90 + (hue & 0x7F), 90 + ((hue >> 8) & 0x7F), 90 + ((hue >> 16) & 0x7F), 255);
			list->AddRectFilled(ImVec2(x0, y + 2.f), ImVec2(x1, y + rowHeight - 2.f), color, 2.f);
			if (ImGui::IsMouseHoveringRect(ImVec2(x0, y), ImVec2(x1, y + rowHeight)))
			{
				ImGui::SetTooltip("%s\n%.3f ms (at %.3f ms)", sample.Label, sample.EndMs - sample.StartMs, sample.StartMs);
			}
		}
		ImGui::Dummy(ImVec2(width + 70.f, rowHeight * (float)threads + 4.f));
		ImGui::TextDisabled("Time from the start of the frame, %.2f ms across. Hover a bar for its job.", span);
		ImGui::End();
	}

	void Editor::DrawStats(float /*deltaSeconds*/)
	{
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 10.f, viewport->WorkPos.y + viewport->WorkSize.y - 10.f), ImGuiCond_Always, ImVec2(1.f, 1.f));
		ImGui::SetNextWindowBgAlpha(0.65f);
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing
			| ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
		if (!ImGui::Begin("Stats", &m_ShowStats, flags))
		{
			ImGui::End();
			return;
		}

		const GpuProfiler& profiler = *m_Context.Profiler;
		const GrassRenderer& grass = *m_Context.Grass;
		const GrassRenderer::Stats& stats = grass.GetStats();
		const GrassSettings& settings = grass.GetSettings();
		const bool meshPath = grass.GetPath() == GrassRenderer::Path::MeshShader;

		ImGui::Text("Frame  %.2f ms  (%.0f fps)", m_SmoothedFrameMs, 1000.f / std::max(m_SmoothedFrameMs, 0.001f));
		ImGui::Text("GPU    %.2f ms", profiler.GetMilliseconds("Frame"));
		ImGui::Separator();
		if (meshPath)
		{
			ImGui::Text("Grass [mesh shader]  cull %.2f + AS/MS %.2f ms", profiler.GetMilliseconds("Grass.Cull"), profiler.GetMilliseconds("Grass.Mesh"));
		}
		else
		{
			ImGui::Text("Grass [compute]  cull %.2f + gen %.2f + draw %.2f ms", profiler.GetMilliseconds("Grass.Cull"),
				profiler.GetMilliseconds("Grass.Generate"), profiler.GetMilliseconds("Grass.Draw"));
		}
		if (meshPath)
		{
			ImGui::Text("Blades  %.0fk near,  %.0fk far  (no buffers on this path)", stats.NearBlades / 1000.f, stats.FarBlades / 1000.f);
		}
		else
		{
			ImGui::Text("Blades  %.0fk / %.0fk near,  %.0fk / %.0fk far", stats.NearBlades / 1000.f, grass.GetNearCapacity() / 1000.f,
				stats.FarBlades / 1000.f, grass.GetFarCapacity() / 1000.f);
			if (grass.IsBladeBufferFull())
			{
				ImGui::TextColored(ImVec4(1.f, 0.35f, 0.25f, 1.f), "Blade buffers full: blades are missing. Lower the LOD 0 distance.");
			}
		}
		std::string tiles = "Tiles per LOD ";
		for (uint32_t lod = 0; lod < settings.GetLodCount(); ++lod)
		{
			tiles += (lod == 0 ? " " : " / ") + std::to_string(stats.TilesPerLod[lod]);
		}
		ImGui::TextUnformatted(tiles.c_str());
		ImGui::Separator();
		ImGui::Text("Grass memory %.2f ms   (%s grid)", profiler.GetMilliseconds("Grass.Memory"), m_Context.Grass->IsEndlessActive() ? "endless" : "pitch");
		ImGui::Text("Ground %.2f ms   Objects %.2f ms (%u draws)   UI %.2f ms", profiler.GetMilliseconds("Ground"), profiler.GetMilliseconds("Objects"),
			m_Context.Objects->GetDrawCount(), profiler.GetMilliseconds("UI"));
		if (m_Context.Options->Shadows.Enabled)
		{
			ImGui::Text("Shadows %.2f ms   (%u object draws into %d cascades)", profiler.GetMilliseconds("Shadows"),
				m_Context.Objects->GetShadowDrawCount(), m_Context.Options->Shadows.CascadeCount);
		}

		ImGui::End();
	}

	// ---------------------------------------------------------------------------------------------
	// Benchmark
	// ---------------------------------------------------------------------------------------------

	namespace
	{
		const char* const kBenchmarkPlanPath = "Saved/Benchmark.json";
	}

	void Editor::LoadBenchmarkPlan()
	{
		if (m_Context.Bench == nullptr || !std::filesystem::exists(kBenchmarkPlanPath))
		{
			return;
		}
		Json json;
		std::string error;
		if (!LoadJsonFile(kBenchmarkPlanPath, json, error) || !Benchmark::LoadPlan(json, m_Context.Bench->EditPlan(), error))
		{
			GE_LOG("%s: %s (the default plan is used)", kBenchmarkPlanPath, error.c_str());
		}
	}

	void Editor::DrawBenchmarkPanel()
	{
		ImGui::SetNextWindowSize(ImVec2(520.f, 560.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Benchmark", &m_ShowBenchmark))
		{
			ImGui::End();
			return;
		}
		Benchmark& bench = *m_Context.Bench;
		Benchmark::Plan& plan = bench.EditPlan();
		Camera& camera = *m_Context.ViewCamera;

		ImGui::TextWrapped("Still camera shots, each measured under every ticked setup with the GPU timers. "
			"While it runs vsync is off, the panels are hidden and the title bar shows the progress; Esc cancels. "
			"The results go to Saved/Benchmarks/ (summary.csv, frames.csv, report.txt).");
		ImGui::Spacing();

		ImGui::SetNextItemWidth(120.f);
		ImGui::InputInt("Warm-up frames", &plan.WarmupFrames);
		ImGui::SetNextItemWidth(120.f);
		ImGui::InputInt("Measured frames", &plan.MeasureFrames);
		plan.WarmupFrames = std::clamp(plan.WarmupFrames, 2, 10000);
		plan.MeasureFrames = std::clamp(plan.MeasureFrames, 1, 100000);

		// ---- Setups ----
		int enabledSetups = 0;
		if (ImGui::CollapsingHeader("Setups", ImGuiTreeNodeFlags_DefaultOpen))
		{
			ImGui::TextDisabled("What each one changes is in Saved/Benchmark.json (Save plan, edit, Reload).");
			for (size_t i = 0; i < plan.Setups.size(); ++i)
			{
				Benchmark::Setup& setup = plan.Setups[i];
				ImGui::PushID((int)i);
				ImGui::Checkbox(setup.Name.c_str(), &setup.Enabled);
				ImGui::SetItemTooltip("%s", setup.Describe().c_str());
				ImGui::PopID();
			}
		}
		for (const Benchmark::Setup& setup : plan.Setups)
		{
			enabledSetups += setup.Enabled ? 1 : 0;
		}

		// ---- Shots ----
		if (ImGui::CollapsingHeader("Shots", ImGuiTreeNodeFlags_DefaultOpen))
		{
			int remove = -1;
			for (size_t i = 0; i < plan.Shots.size(); ++i)
			{
				Benchmark::Shot& shot = plan.Shots[i];
				ImGui::PushID((int)i);
				if (ImGui::SmallButton("Look"))
				{
					camera.SetPosition(shot.Position);
					camera.SetRotation(XMConvertToRadians(shot.YawDegrees), XMConvertToRadians(shot.PitchDegrees));
				}
				ImGui::SetItemTooltip("Move the editor camera to this shot");
				ImGui::SameLine();
				if (ImGui::SmallButton("Remove"))
				{
					remove = (int)i;
				}
				ImGui::SameLine();
				ImGui::Text("%zu. %s", i + 1, shot.Name.c_str());
				ImGui::PopID();
			}
			if (remove >= 0)
			{
				plan.Shots.erase(plan.Shots.begin() + remove);
			}
			ImGui::SetNextItemWidth(200.f);
			ImGui::InputText("##shotName", m_NewShotName, sizeof(m_NewShotName));
			ImGui::SameLine();
			if (ImGui::Button("Add the camera as a shot"))
			{
				Benchmark::Shot shot;
				shot.Name = m_NewShotName[0] != '\0' ? m_NewShotName : "Shot";
				shot.Position = camera.GetPosition();
				shot.YawDegrees = XMConvertToDegrees(camera.GetYaw());
				shot.PitchDegrees = XMConvertToDegrees(camera.GetPitch());
				plan.Shots.push_back(shot);
			}
		}

		// ---- Run ----
		const int steps = enabledSetups * (int)plan.Shots.size();
		ImGui::Separator();
		ImGui::Text("%d steps, %d frames (about %.0f s at 200 fps)", steps, steps * (plan.WarmupFrames + plan.MeasureFrames),
			steps * (plan.WarmupFrames + plan.MeasureFrames) / 200.f);
#if defined(_DEBUG)
		ImGui::TextColored(ImVec4(1.f, 0.85f, 0.4f, 1.f), "Debug build: the numbers include the debug layer and unoptimised code. Measure in Release.");
#endif
		ImGui::BeginDisabled(m_Playing || steps == 0 || bench.IsRunning());
		if (ImGui::Button("Run benchmark", ImVec2(160.f, 0.f)))
		{
			bench.RequestStart();
		}
		ImGui::EndDisabled();
		if (m_Playing)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("Stop playing first.");
		}
		ImGui::SameLine();
		if (ImGui::Button("Save plan"))
		{
			SetStatus(SaveJsonFile(kBenchmarkPlanPath, Benchmark::SavePlan(plan)) ? std::string("Saved ") + kBenchmarkPlanPath : std::string("Could not save ") + kBenchmarkPlanPath);
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload plan"))
		{
			LoadBenchmarkPlan();
		}
		ImGui::SameLine();
		if (ImGui::Button("Defaults"))
		{
			plan = Benchmark::MakeDefaultPlan();
		}

		// ---- Results of the last run ----
		const std::vector<Benchmark::StepResult>& results = bench.GetResults();
		if (!results.empty() && !bench.IsRunning())
		{
			ImGui::Separator();
			ImGui::Text("Last run%s: GPU frame time, median ms", bench.WasCancelled() ? " (cancelled)" : "");
			if (ImGui::BeginTable("results", (int)plan.Shots.size() + 1, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
			{
				ImGui::TableSetupColumn("Setup");
				for (size_t shot = 0; shot < plan.Shots.size(); ++shot)
				{
					ImGui::TableSetupColumn(("Shot " + std::to_string(shot + 1)).c_str());
				}
				ImGui::TableHeadersRow();
				for (const Benchmark::Setup& setup : plan.Setups)
				{
					bool any = false;
					for (const Benchmark::StepResult& result : results)
					{
						any |= result.Setup == setup.Name;
					}
					if (!any)
					{
						continue;
					}
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(setup.Name.c_str());
					for (const Benchmark::Shot& shot : plan.Shots)
					{
						ImGui::TableNextColumn();
						for (const Benchmark::StepResult& result : results)
						{
							if (result.Setup == setup.Name && result.Shot == shot.Name)
							{
								if (result.Skipped)
								{
									ImGui::TextDisabled("skipped");
								}
								else
								{
									ImGui::Text("%.2f", result.GpuMedian);
									ImGui::SetItemTooltip("average %.2f, 95%% %.2f ms\n%.0fk near, %.0fk far blades", result.GpuAverage, result.GpuP95,
										result.NearBlades / 1000.0, result.FarBlades / 1000.0);
								}
							}
						}
					}
				}
				ImGui::EndTable();
			}
			if (!bench.GetLastFolder().empty())
			{
				ImGui::TextDisabled("%s", PathToUtf8(bench.GetLastFolder()).c_str());
				if (ImGui::Button("Open results folder"))
				{
					ShellExecuteW(nullptr, L"open", bench.GetLastFolder().wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
				}
			}
		}
		ImGui::End();
	}

	void Editor::DrawHelp()
	{
		ImGui::SetNextWindowSize(ImVec2(430.f, 0.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Controls", &m_ShowHelp, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::End();
			return;
		}
		ImGui::SeparatorText("Camera");
		ImGui::BulletText("Hold the right mouse button and move: look around");
		ImGui::BulletText("W / S, A / D, E / Q: move;  Shift fast, Ctrl slow");
		ImGui::SeparatorText("Objects");
		ImGui::BulletText("Left-click: select;  drag: move over the ground");
		ImGui::BulletText("Double-click in the Hierarchy: fly the camera there");
		ImGui::BulletText("Del: delete;  Ctrl+D: duplicate");
		ImGui::SeparatorText("View");
		ImGui::BulletText("Tab: hide / show the UI;  F3: the AI in 3D (also while playing)");
		ImGui::BulletText("G grass, M render path, L debug view, F freeze culling");
		ImGui::BulletText("R reload shaders, V vsync, Esc quit");
		ImGui::SeparatorText("Playing (Ctrl+P)");
		ImGui::BulletText("Mouse: look (no button needed);  W A S D: move;  Space: dash with the ball (double speed, 1 s)");
		ImGui::BulletText("Hold left click: charge a kick, release to kick;  Q / E: scan");
		ImGui::BulletText("Right click while charging: no kick, a fake pass");
		ImGui::BulletText("R: try again / ball to your feet;  Esc: the game's menu;  Tab: hide / show the editor");
		ImGui::BulletText("Ctrl+P or EXIT GAME: back to the editor");
		ImGui::End();
	}
}
