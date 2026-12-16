#include "gpu/ShaderCompiler.h"

#include "core/Log.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>

namespace ge
{
	namespace
	{
		/** The DXC objects, created once on first use. */
		struct DxcContext
		{
			HMODULE Module = nullptr;
			ComPtr<IDxcUtils> Utils;
			ComPtr<IDxcCompiler3> Compiler;
			ComPtr<IDxcIncludeHandler> IncludeHandler;
			bool bTried = false;
		};

		DxcContext& GetDxc()
		{
			static DxcContext context;
			if (context.bTried)
			{
				return context;
			}
			context.bTried = true;

			// Loaded at run time instead of linked, so a missing DLL gives a clear message instead of
			// "the program can't start". Windows looks next to the exe first.
			context.Module = LoadLibraryW(L"dxcompiler.dll");
			if (context.Module == nullptr)
			{
				GE_LOG("dxcompiler.dll not found next to the exe. The post-build step copies it from the Windows SDK "
					"(bin\\<version>\\x64); rebuild, or copy dxcompiler.dll and dxil.dll by hand.");
				return context;
			}

			auto createInstance = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(context.Module, "DxcCreateInstance"));
			if (createInstance == nullptr)
			{
				GE_LOG("dxcompiler.dll has no DxcCreateInstance");
				return context;
			}

			GE_CHECK_HR(createInstance(CLSID_DxcUtils, IID_PPV_ARGS(&context.Utils)));
			GE_CHECK_HR(createInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&context.Compiler)));
			// Resolves #include "..." relative to the including file and the -I folders.
			GE_CHECK_HR(context.Utils->CreateDefaultIncludeHandler(&context.IncludeHandler));
			return context;
		}

		std::string ToUtf8(const std::wstring& text)
		{
			if (text.empty())
			{
				return {};
			}
			const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
			std::string result((size_t)length, '\0');
			WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), result.data(), length, nullptr, nullptr);
			return result;
		}

		// ---- What was asked for, for the export ----

		/** One shader or root signature the engine asked for. */
		struct Request
		{
			bool RootSignature = false;
			std::wstring File;
			std::wstring Entry;			// entry point, or the root signature's macro
			std::wstring Target;
			std::vector<ShaderDefine> Defines;
			ShaderOptimisation Optimisation = ShaderOptimisation::Build;	// Light/Unoptimised: the same in every build and in the export
		};

		struct Registry
		{
			std::mutex Mutex;
			std::map<std::string, Request> Requests;	// by key
			std::wstring PrecompiledFolder;				// empty: compile
		};

		Registry& GetRegistry()
		{
			static Registry registry;
			return registry;
		}

		/** Names a request exactly: the same request always gives the same key (and file). */
		std::string MakeKey(const Request& request)
		{
			std::string key = request.RootSignature ? "rootsig|" : "shader|";
			key += ToUtf8(request.File) + "|" + ToUtf8(request.Entry) + "|" + ToUtf8(request.Target);
			for (const ShaderDefine& define : request.Defines)
			{
				key += "|" + ToUtf8(define.Name) + "=" + ToUtf8(define.Value);
			}
			if (request.Optimisation == ShaderOptimisation::Light)
			{
				key += "|O1";
			}
			else if (request.Optimisation == ShaderOptimisation::Unoptimised)
			{
				key += "|Od";
			}
			return key;
		}

		/** The key's file name: a 64-bit FNV-1a hash in hex (short, and safe in any file system). */
		std::wstring MakeFileName(const std::string& key)
		{
			uint64_t hash = 14695981039346656037ull;
			for (const char c : key)
			{
				hash ^= (uint8_t)c;
				hash *= 1099511628211ull;
			}
			wchar_t name[32];
			swprintf_s(name, L"%016llx.bin", (unsigned long long)hash);
			return name;
		}

		/** Remembers the request; in an exported game, reads its file instead of compiling. */
		bool Remember(const Request& request, ShaderBlob& precompiled, bool& usePrecompiled)
		{
			Registry& registry = GetRegistry();
			const std::string key = MakeKey(request);
			std::wstring folder;
			{
				std::lock_guard<std::mutex> lock(registry.Mutex);
				registry.Requests[key] = request;
				folder = registry.PrecompiledFolder;
			}
			usePrecompiled = !folder.empty();
			if (!usePrecompiled)
			{
				return true;
			}
			std::ifstream file(std::filesystem::path(folder + MakeFileName(key)), std::ios::binary);
			if (!file)
			{
				GE_LOG("Shader not in the exported game (was it used in the editor before exporting?): %s", key.c_str());
				return false;
			}
			auto bytes = std::make_shared<std::vector<uint8_t>>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
			precompiled.Bytes = std::move(bytes);
			return precompiled.IsValid();
		}

		/** optimised: -O3 when the request leaves it to the build; Light and Unoptimised requests override it. */
		std::vector<std::wstring> MakeShaderArguments(const Request& request, bool optimised)
		{
			std::vector<std::wstring> arguments = {
				L"-E", request.Entry,
				L"-T", request.Target,
				L"-HV", L"2021",
				L"-Zpr",							// row-major matrices, see ShaderShared.h
				L"-I", GetShaderDirectory(),
			};
			if (request.Optimisation == ShaderOptimisation::Light)
			{
				arguments.push_back(L"-O1");
			}
			else if (optimised && request.Optimisation == ShaderOptimisation::Build)
			{
				arguments.push_back(L"-O3");
			}
			else
			{
				// Debug info inside the blob, for PIX / RenderDoc.
				arguments.insert(arguments.end(), { L"-Zi", L"-Qembed_debug", L"-Od" });
			}
			for (const ShaderDefine& define : request.Defines)
			{
				arguments.push_back(L"-D");
				arguments.push_back(define.Value.empty() ? define.Name : define.Name + L"=" + define.Value);
			}
			return arguments;
		}

		std::vector<std::wstring> MakeRootSignatureArguments(const Request& request)
		{
			// For the rootsig target, -E names the #define that holds the root signature string.
			return { L"-E", request.Entry, L"-T", L"rootsig_1_1", L"-I", GetShaderDirectory() };
		}

		/** Shared by shaders and root signatures: everything except the arguments is the same. */
		ShaderBlob Compile(const wchar_t* fileName, const std::vector<std::wstring>& arguments)
		{
			DxcContext& dxc = GetDxc();
			if (!dxc.Compiler)
			{
				return {};
			}

			const std::wstring path = GetShaderDirectory() + fileName;

			ComPtr<IDxcBlobEncoding> source;
			if (FAILED(dxc.Utils->LoadFile(path.c_str(), nullptr, &source)))
			{
				GE_LOG("Cannot read shader file %s", ToUtf8(path).c_str());
				return {};
			}

			DxcBuffer sourceBuffer = {};
			sourceBuffer.Ptr = source->GetBufferPointer();
			sourceBuffer.Size = source->GetBufferSize();
			sourceBuffer.Encoding = DXC_CP_ACP;	// let DXC detect UTF-8 / ASCII

			// The file name goes first so error messages and PIX show it.
			std::vector<LPCWSTR> argumentPointers;
			argumentPointers.push_back(path.c_str());
			for (const std::wstring& argument : arguments)
			{
				argumentPointers.push_back(argument.c_str());
			}

			ComPtr<IDxcResult> result;
			GE_CHECK_HR(dxc.Compiler->Compile(&sourceBuffer, argumentPointers.data(), (UINT32)argumentPointers.size(),
				dxc.IncludeHandler.Get(), IID_PPV_ARGS(&result)));

			// Errors and warnings, also when compiling worked.
			ComPtr<IDxcBlobUtf8> messages;
			if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&messages), nullptr)) && messages && messages->GetStringLength() > 0)
			{
				GE_LOG("%s", messages->GetStringPointer());
			}

			HRESULT status = E_FAIL;
			result->GetStatus(&status);
			if (FAILED(status))
			{
				GE_LOG("Shader compile failed: %s", ToUtf8(path).c_str());
				return {};
			}

			ShaderBlob blob;
			GE_CHECK_HR(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&blob.Blob), nullptr));
			return blob;
		}
	}

	D3D12_SHADER_BYTECODE ShaderBlob::GetBytecode() const
	{
		D3D12_SHADER_BYTECODE bytecode = {};
		if (Blob)
		{
			bytecode.pShaderBytecode = Blob->GetBufferPointer();
			bytecode.BytecodeLength = Blob->GetBufferSize();
		}
		else if (Bytes)
		{
			bytecode.pShaderBytecode = Bytes->data();
			bytecode.BytecodeLength = Bytes->size();
		}
		return bytecode;
	}

	ShaderBlob CompileShader(const wchar_t* fileName, const wchar_t* entryPoint, const wchar_t* target, const std::vector<ShaderDefine>& defines,
		ShaderOptimisation optimisation)
	{
		Request request;
		request.File = fileName;
		request.Entry = entryPoint;
		request.Target = target;
		request.Defines = defines;
		request.Optimisation = optimisation;
		ShaderBlob precompiled;
		bool usePrecompiled = false;
		if (!Remember(request, precompiled, usePrecompiled) || usePrecompiled)
		{
			return precompiled;
		}
#if defined(_DEBUG)
		return Compile(fileName, MakeShaderArguments(request, false));
#else
		return Compile(fileName, MakeShaderArguments(request, true));
#endif
	}

	ShaderBlob CompileRootSignature(const wchar_t* fileName, const wchar_t* macroName)
	{
		Request request;
		request.RootSignature = true;
		request.File = fileName;
		request.Entry = macroName;
		request.Target = L"rootsig_1_1";
		ShaderBlob precompiled;
		bool usePrecompiled = false;
		if (!Remember(request, precompiled, usePrecompiled) || usePrecompiled)
		{
			return precompiled;
		}
		return Compile(fileName, MakeRootSignatureArguments(request));
	}

	const char* GetOptimisationName(ShaderOptimisation optimisation)
	{
		switch (optimisation)
		{
		case ShaderOptimisation::Light: return "-O1";
		case ShaderOptimisation::Unoptimised: return "-Od";
		default:
#if defined(_DEBUG)
			return "-Od (Debug build)";
#else
			return "-O3";
#endif
		}
	}

	void UsePrecompiledShaders(const std::wstring& folder)
	{
		Registry& registry = GetRegistry();
		std::lock_guard<std::mutex> lock(registry.Mutex);
		registry.PrecompiledFolder = folder;
		if (!registry.PrecompiledFolder.empty() && registry.PrecompiledFolder.back() != L'\\' && registry.PrecompiledFolder.back() != L'/')
		{
			registry.PrecompiledFolder += L'\\';
		}
	}

	bool IsUsingPrecompiledShaders()
	{
		Registry& registry = GetRegistry();
		std::lock_guard<std::mutex> lock(registry.Mutex);
		return !registry.PrecompiledFolder.empty();
	}

	int ExportCompiledShaders(const std::wstring& folder)
	{
		std::map<std::string, Request> requests;
		{
			Registry& registry = GetRegistry();
			std::lock_guard<std::mutex> lock(registry.Mutex);
			if (!registry.PrecompiledFolder.empty())
			{
				GE_LOG("Shader export: this is an exported game, it has no shader source to compile");
				return -1;
			}
			requests = registry.Requests;
		}

		std::wstring base = folder;
		if (!base.empty() && base.back() != L'\\' && base.back() != L'/')
		{
			base += L'\\';
		}
		std::ofstream index(std::filesystem::path(base + L"index.txt"));
		index << "# Shaders compiled for this exported game: file, then what it is (kind|file|entry|target|defines)\n";
		int written = 0;
		bool failed = false;
		for (const auto& [key, request] : requests)
		{
			// Optimised and without debug info, also when exporting from a Debug build.
			const ShaderBlob blob = request.RootSignature ? Compile(request.File.c_str(), MakeRootSignatureArguments(request))
				: Compile(request.File.c_str(), MakeShaderArguments(request, true));
			if (!blob.IsValid())
			{
				GE_LOG("Shader export: %s did not compile", key.c_str());
				failed = true;
				continue;
			}
			const std::wstring name = MakeFileName(key);
			std::ofstream file(std::filesystem::path(base + name), std::ios::binary);
			const D3D12_SHADER_BYTECODE bytes = blob.GetBytecode();
			file.write(static_cast<const char*>(bytes.pShaderBytecode), (std::streamsize)bytes.BytecodeLength);
			if (!file)
			{
				GE_LOG("Shader export: cannot write %s", ToUtf8(base + name).c_str());
				failed = true;
				continue;
			}
			index << ToUtf8(name) << "  " << key << "\n";
			++written;
		}
		return failed ? -1 : written;
	}

	ComPtr<ID3D12RootSignature> CreateRootSignature(ID3D12Device* device, const ShaderBlob& blob, const wchar_t* debugName)
	{
		if (!blob.IsValid())
		{
			return nullptr;
		}
		ComPtr<ID3D12RootSignature> rootSignature;
		const D3D12_SHADER_BYTECODE bytes = blob.GetBytecode();
		if (FAILED(device->CreateRootSignature(0, bytes.pShaderBytecode, bytes.BytecodeLength, IID_PPV_ARGS(&rootSignature))))
		{
			GE_LOG("CreateRootSignature failed for %s", ToUtf8(debugName).c_str());
			return nullptr;
		}
		rootSignature->SetName(debugName);
		return rootSignature;
	}

	const std::wstring& GetShaderDirectory()
	{
		// Look for a "shaders" folder in the working directory, then next to the exe and up to three
		// folders above it (bin\Debug\grassengine.exe -> project folder). This works both from Visual
		// Studio and when the exe is started by double-clicking it. Absolute, because DXC needs it for -I.
		static const std::wstring directory = []()
		{
			auto hasShaders = [](const std::wstring& folder)
			{
				const DWORD attributes = GetFileAttributesW((folder + L"shaders").c_str());
				return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
			};

			wchar_t currentDirectory[MAX_PATH] = {};
			GetCurrentDirectoryW(MAX_PATH, currentDirectory);
			std::wstring current(currentDirectory);
			if (!current.empty() && current.back() != L'\\')
			{
				current += L'\\';
			}
			if (hasShaders(current))
			{
				return current + L"shaders\\";
			}

			wchar_t exePath[MAX_PATH] = {};
			GetModuleFileNameW(nullptr, exePath, MAX_PATH);
			std::wstring folder(exePath);
			for (int level = 0; level < 4; ++level)
			{
				const size_t slash = folder.find_last_of(L"\\/");
				if (slash == std::wstring::npos)
				{
					break;
				}
				folder.resize(slash + 1);	// keep the trailing slash
				if (hasShaders(folder))
				{
					return folder + L"shaders\\";
				}
				folder.resize(slash);		// drop the slash, so the next find goes one level up
			}

			GE_LOG("Could not find the shaders folder; looking in .\\shaders\\");
			return current + L"shaders\\";
		}();
		return directory;
	}
}
