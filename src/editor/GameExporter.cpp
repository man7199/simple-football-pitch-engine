#include "editor/GameExporter.h"

#include "core/Json.h"
#include "core/Log.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <system_error>

namespace ge
{
	namespace fs = std::filesystem;

	namespace
	{
		// What an export writes besides the exe: removed before exporting over an earlier one, and
		// nothing else in the folder is touched.
		const char* const kExportedEntries[] = { "README.txt", "log.txt", "shaders", "scenes", "Saved", "assets" };

		bool WriteTextFile(const fs::path& path, const std::string& text, std::string& error)
		{
			std::error_code code;
			fs::create_directories(path.parent_path(), code);
			std::ofstream file(path, std::ios::binary);
			file.write(text.data(), (std::streamsize)text.size());
			if (!file)
			{
				error = "cannot write " + PathToUtf8(path);
				return false;
			}
			return true;
		}

		bool ReadTextFile(const fs::path& path, std::string& text)
		{
			std::ifstream file(path, std::ios::binary);
			if (!file)
			{
				return false;
			}
			text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
			return true;
		}

		/** True if inner is folder itself or somewhere inside it (both made absolute and tidied first). */
		bool IsInside(const fs::path& inner, const fs::path& folder)
		{
			std::error_code code;
			const fs::path a = fs::weakly_canonical(fs::absolute(inner), code);
			const fs::path b = fs::weakly_canonical(fs::absolute(folder), code);
			auto ai = a.begin();
			for (auto bi = b.begin(); bi != b.end(); ++bi, ++ai)
			{
				if (bi->empty())
				{
					continue;	// a trailing separator
				}
				if (ai == a.end() || *ai != *bi)
				{
					return false;
				}
			}
			return true;
		}

		std::string MakeTimestamp()
		{
			const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
			std::tm local = {};
#if defined(_WIN32)
			localtime_s(&local, &now);
#else
			localtime_r(&now, &local);
#endif
			char text[32];
			std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &local);
			return text;
		}

		std::string MakeReadme(const GameExportJob& job, const std::string& exeName)
		{
			std::string text;
			text += job.GameName + "\r\n";
			text += std::string(job.GameName.size(), '=') + "\r\n\r\n";
			text += "Run " + exeName + ". The folder can be moved anywhere; keep its files together.\r\n\r\n";
			text += "Needs\r\n";
			text += "-----\r\n";
			text += "- 64-bit Windows 10 or 11.\r\n";
			text += "- A DirectX 12 graphics card with Shader Model 6.5 (NVIDIA GTX 10 series, AMD RX 5000,\r\n";
			text += "  Intel Arc or later) and a current driver. Mesh shaders are used when the card has them.\r\n";
			if (job.Configuration != "Release")
			{
				text += "- This is a " + job.Configuration + " build: it also needs Visual Studio's debug runtime\r\n";
				text += "  and the Graphics Tools (DirectX debug layer), so it only runs on a developer's PC.\r\n";
			}
			text += "\r\n";
			if (!job.GameReadme.empty())
			{
				text += job.GameReadme;
				if (text.size() < 2 || text.compare(text.size() - 2, 2, "\r\n") != 0)
				{
					text += "\r\n";
				}
				text += "\r\n";
			}
			text += "If it does not start\r\n";
			text += "--------------------\r\n";
			text += "log.txt (written next to the exe at every start) says what went wrong.\r\n\r\n";
			text += "Files\r\n";
			text += "-----\r\n";
			text += "game.json                  marks this folder as a game; without it the exe opens the editor\r\n";
			text += "shaders/compiled/          the shaders, compiled when the game was exported\r\n";
			text += "scenes/Main.scene.json     the scene\r\n";
			text += "Saved/EngineSettings.json  the grass, sky and view settings\r\n";
			text += "assets/                    sounds\r\n\r\n";
			text += "Exported " + MakeTimestamp() + " (" + job.Configuration + " build).\r\n";
			return text;
		}

		void CountFiles(const fs::path& folder, GameExportResult& result)
		{
			std::error_code code;
			for (fs::recursive_directory_iterator it(folder, code), end; !code && it != end; it.increment(code))
			{
				if (it->is_regular_file(code))
				{
					++result.FileCount;
					result.TotalBytes += it->file_size(code);
				}
			}
		}

		GameExportResult Fail(const std::string& message)
		{
			GameExportResult result;
			result.Message = "Export failed: " + message;
			GE_LOG("%s", result.Message.c_str());
			return result;
		}
	}

	fs::path PathFromUtf8(const std::string& text)
	{
		return fs::path(std::u8string(text.begin(), text.end()));
	}

	std::string PathToUtf8(const fs::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	bool IsValidGameName(const std::string& name)
	{
		if (name.empty() || name.size() > 64 || name.front() == ' ' || name.back() == ' ')
		{
			return false;
		}
		for (const char c : name)
		{
			const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
			if (!ok)
			{
				return false;
			}
		}
		return true;
	}

	GameExportResult ExportGame(const GameExportJob& job)
	{
		std::error_code code;
		const fs::path out = job.OutputFolder;

		// ---- Check before touching anything ----
		if (!IsValidGameName(job.GameName))
		{
			return Fail("the name must be 1-64 letters, digits, spaces, '-' or '_'");
		}
		if (out.empty())
		{
			return Fail("no output folder");
		}
		if (!fs::is_regular_file(job.ExePath, code))
		{
			return Fail("cannot find the running exe (" + PathToUtf8(job.ExePath) + ")");
		}
		if (!job.ExportShaders)
		{
			return Fail("no shader export");
		}
		if (job.SceneText.empty())
		{
			return Fail("the scene is empty");
		}
		// Copying assets/ into a folder inside it would never end; exporting over the exe would lose it.
		if (fs::exists(job.AssetsFolder, code) && IsInside(out, job.AssetsFolder))
		{
			return Fail("the output folder is inside " + PathToUtf8(job.AssetsFolder));
		}
		if (IsInside(job.ExePath.parent_path(), out))
		{
			return Fail("the output folder holds the running exe; pick another one");
		}

		const fs::path manifestPath = out / "game.json";
		if (fs::exists(out, code))
		{
			if (!fs::is_directory(out, code))
			{
				return Fail(PathToUtf8(out) + " is a file");
			}
			const bool empty = fs::directory_iterator(out, code) == fs::directory_iterator();
			if (!empty && !fs::exists(manifestPath, code))
			{
				// Never clear a folder that is not an earlier export: it could be anything.
				return Fail(PathToUtf8(out) + " is not empty and is not an earlier export (no game.json)");
			}
		}

		// ---- Replace an earlier export: only what an export writes ----
		if (fs::exists(manifestPath, code))
		{
			Json old;
			std::string oldText;
			std::string error;
			if (ReadTextFile(manifestPath, oldText) && ParseJson(oldText, old, error))
			{
				const std::string& oldExe = JsonString(JsonGet(old, "exe"));
				if (!oldExe.empty() && fs::path(oldExe).filename() == fs::path(oldExe))	// a bare file name only
				{
					fs::remove(out / oldExe, code);
				}
			}
			for (const char* entry : kExportedEntries)
			{
				fs::remove_all(out / entry, code);
				if (code)
				{
					return Fail("cannot remove the earlier " + PathToUtf8(out / entry) + " (is the game still running?)");
				}
			}
		}
		fs::create_directories(out, code);
		if (code)
		{
			return Fail("cannot make " + PathToUtf8(out) + ": " + code.message());
		}

		// A first manifest straight away, so a folder left half-written (a failure below) is still an
		// earlier export that the next try may replace. The final one is written last.
		{
			Json unfinished = Json::object();
			unfinished["name"] = Json(job.GameName);
			unfinished["exe"] = Json(job.GameName + ".exe");
			unfinished["complete"] = Json(false);
			std::string error;
			if (!WriteTextFile(manifestPath, WriteJson(unfinished), error))
			{
				return Fail(error);
			}
		}

		GameExportResult result;

		// ---- The program ----
		const std::string exeName = job.GameName + ".exe";
		fs::copy_file(job.ExePath, out / exeName, fs::copy_options::overwrite_existing, code);
		if (code)
		{
			return Fail("cannot copy the exe: " + code.message() + " (is the exported game still running?)");
		}

		// ---- Shaders, compiled now ----
		const fs::path shaderFolder = out / "shaders" / "compiled";
		fs::create_directories(shaderFolder, code);
		result.ShaderCount = job.ExportShaders(shaderFolder);
		if (result.ShaderCount <= 0)
		{
			return Fail("the shaders did not compile (see the log)");
		}

		// ---- Scene and settings, as they are in the editor now ----
		std::string error;
		if (!WriteTextFile(out / "scenes" / "Main.scene.json", job.SceneText, error) ||
			!WriteTextFile(out / "Saved" / "EngineSettings.json", job.SettingsText, error))
		{
			return Fail(error);
		}

		// ---- Sounds and anything else under assets/ ----
		if (fs::is_directory(job.AssetsFolder, code))
		{
			fs::copy(job.AssetsFolder, out / "assets", fs::copy_options::recursive | fs::copy_options::overwrite_existing, code);
			if (code)
			{
				return Fail("cannot copy " + PathToUtf8(job.AssetsFolder) + ": " + code.message());
			}
		}
		else
		{
			result.Warnings.push_back("no assets folder: the game uses its built-in sounds");
		}

		// ---- The DLLs next to the exe (vcpkg's, e.g. llama.cpp's; not the shader compiler: the game's
		// shaders are compiled already) ----
		for (fs::directory_iterator it(job.ExePath.parent_path(), code), end; !code && it != end; it.increment(code))
		{
			const fs::path& file = it->path();
			std::string name = PathToUtf8(file.filename());
			std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
			if (!it->is_regular_file() || file.extension() != ".dll" || name == "dxcompiler.dll" || name == "dxil.dll")
			{
				continue;
			}
			std::error_code copyCode;
			fs::copy_file(file, out / file.filename(), fs::copy_options::overwrite_existing, copyCode);
			if (copyCode)
			{
				result.Warnings.push_back("could not copy " + PathToUtf8(file.filename()) + ": " + copyCode.message());
			}
		}
		code.clear();

		// ---- models/ beside assets/ (e.g. the ENDLESS AI director's language model), if there is one ----
		const fs::path models = job.AssetsFolder.parent_path() / "models";
		if (fs::is_directory(models, code))
		{
			fs::copy(models, out / "models", fs::copy_options::recursive | fs::copy_options::overwrite_existing, code);
			if (code)
			{
				result.Warnings.push_back("could not copy models/: " + code.message());
			}
		}
		code.clear();

		// ---- README, then the finished manifest ----
		if (!WriteTextFile(out / "README.txt", MakeReadme(job, exeName), error))
		{
			return Fail(error);
		}
		Json manifest = Json::object();
		manifest["name"] = Json(job.GameName);
		manifest["exe"] = Json(exeName);
		manifest["complete"] = Json(true);
		manifest["configuration"] = Json(job.Configuration);
		manifest["exportedAt"] = Json(MakeTimestamp());
		manifest["shaders"] = Json(result.ShaderCount);
		if (!WriteTextFile(manifestPath, WriteJson(manifest), error))
		{
			return Fail(error);
		}
		if (job.Configuration != "Release")
		{
			result.Warnings.push_back("a " + job.Configuration + " build: it needs the debug runtime and layer, so it only runs on a developer's PC");
		}

		CountFiles(out, result);
		result.Succeeded = true;
		char text[256];
		std::snprintf(text, sizeof(text), "Exported %s: %d files, %.1f MB, %d shaders", job.GameName.c_str(), result.FileCount,
			(double)result.TotalBytes / (1024.0 * 1024.0), result.ShaderCount);
		result.Message = text;
		GE_LOG("%s -> %s", result.Message.c_str(), PathToUtf8(out).c_str());
		for (const std::string& warning : result.Warnings)
		{
			GE_LOG("  note: %s", warning.c_str());
		}
		return result;
	}
}
