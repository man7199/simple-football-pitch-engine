#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ge
{
	/**
	 * File > Export game...: a folder a player can run without Visual Studio or the project.
	 *
	 *   <Name>.exe                    the running program, copied (it is the engine and the game)
	 *   game.json                     the manifest; its presence is what makes the exe start as a game
	 *   shaders/compiled/<hash>.bin   every shader the session used, compiled ahead and optimised
	 *   scenes/Main.scene.json        the scene as it is in the editor now (saved or not)
	 *   Saved/EngineSettings.json     the grass, sky and view settings as they are now
	 *   assets/                       the sounds (and anything else under assets/)
	 *   README.txt                    what it needs and how to play
	 *
	 * The exporter only works on files and on what it is handed, so it can be tested without a GPU; the
	 * editor fills in the job (scene and settings serialised, the shader export from ShaderCompiler).
	 */
	struct GameExportJob
	{
		std::filesystem::path OutputFolder;	// made if missing; an earlier export there is replaced
		std::string GameName;				// the exe's name and the window title (see IsValidGameName)
		std::filesystem::path ExePath;		// the program now running
		std::filesystem::path AssetsFolder;	// copied whole as assets/; skipped if it does not exist
		std::string SceneText;				// scenes/Main.scene.json
		std::string SettingsText;			// Saved/EngineSettings.json
		std::string GameReadme;				// the game's part of README.txt: how to play
		std::string Configuration;			// what the exe was built as: "Release" or "Debug"
		/** Writes the compiled shaders into the folder it is given; returns how many, or -1 on failure. */
		std::function<int(const std::filesystem::path&)> ExportShaders;
	};

	struct GameExportResult
	{
		bool Succeeded = false;
		std::string Message;				// one line for the status bar
		std::vector<std::string> Warnings;	// worth knowing, did not stop the export
		int ShaderCount = 0;
		int FileCount = 0;
		uintmax_t TotalBytes = 0;
	};

	/**
	 * Paths to and from UTF-8 (ImGui's text, the log). On Windows path::string() uses the ANSI code page and
	 * throws on a folder name it cannot represent (a Japanese or Chinese folder on an English Windows).
	 */
	std::filesystem::path PathFromUtf8(const std::string& text);
	std::string PathToUtf8(const std::filesystem::path& path);

	/** 1 to 64 ASCII letters, digits, spaces, '-' and '_', not starting or ending with a space. */
	bool IsValidGameName(const std::string& name);

	/** Writes the folder. On failure the message says why; a half-written folder can be exported over. */
	GameExportResult ExportGame(const GameExportJob& job);
}
