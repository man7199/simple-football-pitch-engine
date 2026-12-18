#include "game/PlayerModel.h"

#include "core/Log.h"
#include "game/BotComponent.h"
#include "game/Figure.h"
#include "game/FigureSkin.h"
#include "game/GameManager.h"
#include "render/MeshRenderer.h"
#include "render/ModelImport.h"
#include "render/SkinnedMesh.h"
#include "scene/Scene.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <system_error>

namespace ge::playermodel
{
	namespace
	{
		constexpr const char* kModelFolder = "assets/models";
		constexpr int kSettleFrames = 20;	// the settings must stay the same this many frames before a load

		struct Loaded
		{
			std::unique_ptr<FigureSkin> Skin;
			std::unique_ptr<SkinnedMesh> Gpu;
		};

		// Every model loaded stays until shut-down: a frame in flight may still draw the one before.
		std::vector<Loaded> g_Models;
		FigureSkin* g_Current = nullptr;
		std::string g_LoadedKey;
		std::string g_PendingKey;
		int g_PendingFrames = 0;
		std::string g_Status = "The code-built figure (no player model chosen)";
		std::vector<std::string> g_Report;

		const GameManagerComponent* FindManager(const Scene& scene)
		{
			for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
			{
				if (const GameManagerComponent* manager = object->GetComponent<GameManagerComponent>())
				{
					return manager;
				}
			}
			return nullptr;
		}

		std::string KeyOf(const GameManagerComponent* manager)
		{
			if (manager == nullptr || manager->PlayerModel.empty())
			{
				return {};
			}
			char numbers[64];
			std::snprintf(numbers, sizeof(numbers), "|%.2f|%.2f", manager->PlayerModelHeight, manager->PlayerModelTurn);
			return manager->PlayerModel + "|" + manager->HairModel + numbers;
		}

		void Load(const GameManagerComponent& manager, GpuDevice& device)
		{
			ImportedModel body;
			std::string error;
			if (!ImportModel(manager.PlayerModel, body, error))
			{
				g_Status = error;
				GE_LOG("Player model: %s", error.c_str());
				return;
			}
			ImportedModel hair;
			const bool withHair = !manager.HairModel.empty() && ImportModel(manager.HairModel, hair, error);
			if (!manager.HairModel.empty() && !withHair)
			{
				GE_LOG("Player model: hair not used: %s", error.c_str());
			}

			FigureSkinOptions options;
			options.Height = manager.PlayerModelHeight;
			options.Turn = manager.PlayerModelTurn;
			options.HairColor = manager.HairColor;
			Loaded loaded;
			loaded.Skin = std::make_unique<FigureSkin>();
			const bool fitted = BuildFigureSkin(body, withHair ? &hair : nullptr, options, *loaded.Skin, error);
			g_Report = loaded.Skin->Report;
			if (!fitted)
			{
				g_Status = error;
				GE_LOG("Player model: %s", error.c_str());
				return;
			}
			if (loaded.Skin->Mesh.Vertices.size() > 0xFFFFFFu)
			{
				g_Status = "The model is too big";
				return;
			}
			loaded.Gpu = std::make_unique<SkinnedMesh>();
			loaded.Gpu->Create(device, loaded.Skin->Mesh, L"PlayerModel");
			loaded.Skin->Gpu = loaded.Gpu.get();
			loaded.Skin->Mesh = SkinnedMeshData();	// on the GPU now
			g_Current = loaded.Skin.get();
			g_Models.push_back(std::move(loaded));
			figure::SetSkin(g_Current);

			char line[256];
			std::snprintf(line, sizeof(line), "Wearing %s (%u triangles%s)", manager.PlayerModel.c_str(), g_Current->Gpu->GetTriangleCount(),
				withHair ? ", with hair" : "");
			g_Status = line;
			GE_LOG("Player model: %s", line);
		}
	}

	void Update(Scene& scene, GpuDevice& device)
	{
		const GameManagerComponent* manager = FindManager(scene);
		const std::string key = KeyOf(manager);
		if (key != g_LoadedKey)
		{
			// Wait for the settings to settle (a drag in the inspector changes them every frame).
			if (key != g_PendingKey)
			{
				g_PendingKey = key;
				g_PendingFrames = 0;
			}
			if (++g_PendingFrames >= kSettleFrames || key.empty())
			{
				g_LoadedKey = key;
				g_Current = nullptr;
				figure::SetSkin(nullptr);
				g_Report.clear();
				g_Status = "The code-built figure (no player model chosen)";
				if (!key.empty())
				{
					Load(*manager, device);
				}
			}
		}
		if (g_Current != nullptr && manager != nullptr)
		{
			g_Current->HairColor = manager->HairColor;	// no reload for a colour
		}

		// In the editor nothing animates the bots: dress them standing. In play their animation does it.
		if (!scene.IsPlaying())
		{
			for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
			{
				MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
				if (renderer != nullptr && object->GetComponent<BotComponent>() != nullptr && figure::Has(*renderer))
				{
					figure::RefreshSkin(*renderer);
				}
			}
		}
	}

	void Shutdown()
	{
		figure::SetSkin(nullptr);
		g_Current = nullptr;
		g_Models.clear();
	}

	const std::string& GetStatus()
	{
		return g_Status;
	}

	const std::vector<std::string>& GetReport()
	{
		return g_Report;
	}

	std::vector<std::string> ListModelFiles()
	{
		namespace fs = std::filesystem;
		std::vector<std::string> files;
		std::error_code code;
		if (!fs::is_directory(kModelFolder, code))
		{
			return files;
		}
		for (fs::recursive_directory_iterator it(kModelFolder, code), end; !code && it != end; it.increment(code))
		{
			if (!it->is_regular_file(code))
			{
				continue;
			}
			std::string extension = it->path().extension().string();
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return (char)std::tolower(c); });
			if (extension == ".gltf" || extension == ".glb")
			{
				files.push_back(it->path().generic_string());
			}
		}
		std::sort(files.begin(), files.end());
		return files;
	}
}
