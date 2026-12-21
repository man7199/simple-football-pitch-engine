#pragma once

#include "GameModule.h"
#include "game/GrassFootprints.h"
#include "ui/GameHud.h"

#include <vector>

namespace ge
{
	class GameManagerComponent;
	class PlayerComponent;

	/**
	 * ScanPass, as a game the engine runs (GameModule): it registers the football components, meshes and
	 * sounds, fills the editor's create menu, runs the HUD and menus in play mode, turns the game's
	 * sound events into sounds, and tells the grass about footprints, the endless field and the dead zone.
	 *
	 * Everything football-specific that the engine used to do itself lives here now, so the engine
	 * library has no football in it.
	 */
	class ScanPassGame final : public GameModule
	{
	public:
		void Register() override;
		void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes) override;
		std::vector<SoundDesc> GetSounds() const override;
		void Initialize(const EngineContext& context) override;
		void Shutdown() override;

		void CreateStartScene(Scene& scene) override;
		int UpgradeLoadedScene(Scene& scene) override;
		void DrawCreateMenu(Editor& editor) override;
		void DrawCreateToolbar(Editor& editor) override;
		const char* GetObjectKind(const GameObject& object) const override;
		std::string GetGameName() const override { return "ScanPass"; }
		std::string GetReadme() const override;

		std::string GetPlayProblem(const Scene& scene) const override;
		void OnPlayStarted(Scene& scene) override;
		bool IsMenuOpen() const override { return m_Hud.IsMenuOpen(); }
		bool GetPlayerView(const Scene& scene, PlayerView& out) const override;
		void SetPlayerViewInUse(Scene& scene, bool firstPerson) override;
		bool DrawPlayUi(Scene& scene, const Camera& camera, bool inputAllowed, bool paused) override;
		void OnGameInputResumed(Scene& scene) override;

		void UpdateAssets(Scene& scene) override;
		void PrepareGrass(const Scene& scene, GrassRenderer::FrameInputs& inputs, bool playing) override;
		void PrepareLighting(const Scene& scene, LightingInputs& inputs, bool playing) override;
		void UpdateAudio(const Scene& scene, AudioSystem& audio, bool playing, bool frozen) override;

	private:
		GameObject& SpawnBot(Editor& editor, int side, int role);

		EngineContext m_Context;
		GameHud m_Hud;						// ScanPass' menus and HUD

		// What the grass needs from the game each frame (footprints, a fresh field every run).
		GrassFootprints m_Footprints;
		std::vector<shader::GrassStamp> m_GrassStamps;
		bool m_WasPlaying = false;
		int m_LastRunNumber = -1;
	};
}
