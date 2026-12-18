#pragma once

#include <string>
#include <vector>

namespace ge
{
	class GpuDevice;
	class Scene;

	/**
	 * The bots' player model: the glTF file chosen on the Game Manager (PlayerModel, HairModel),
	 * imported, fitted to the figure (FigureSkin), uploaded, and worn by every figure (figure::SetSkin).
	 * Called every frame (GameModule::UpdateAssets); it only loads when the settings change, and waits
	 * until they have stopped changing for a moment (dragging the height does not reload every frame).
	 */
	namespace playermodel
	{
		void Update(Scene& scene, GpuDevice& device);
		/** Frees the models (the GPU must be idle). */
		void Shutdown();

		/** One line for the inspector: what is worn, or why the model could not be used. */
		const std::string& GetStatus();
		/** How the model's joints were matched to the figure, and its measurements. */
		const std::vector<std::string>& GetReport();
		/** The .gltf and .glb files under assets/models, as paths from the project folder. */
		std::vector<std::string> ListModelFiles();
	}
}
