#pragma once

#include "gpu/D3D12Helpers.h"

#include <dxcapi.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ge
{
	/**
	 * Compiles HLSL from the shaders folder at run time with DXC, Microsoft's shader compiler for shader
	 * model 6 (the one Unreal uses too). Shader model 6 is what wave intrinsics and mesh shaders need.
	 *
	 * DXC is a DLL (dxcompiler.dll, plus dxil.dll which signs the result so the driver accepts it).
	 * Both come with the Windows SDK; the project's post-build step copies them next to the exe, and
	 * this file loads them on first use.
	 *
	 *   ShaderBlob vs = CompileShader(L"Ground.hlsl", L"MainVS", L"vs_6_5");
	 *   ShaderBlob rs = CompileRootSignature(L"Ground.hlsl", L"GROUND_ROOT_SIGNATURE");
	 *
	 * Every shader is compiled with -Zpr (row-major matrices, see ShaderShared.h) and HLSL 2021.
	 * Debug builds add debug info and skip optimisation, so PIX can step through the HLSL.
	 * On errors it logs the compiler's message and returns an empty blob.
	 *
	 * Exported games (File > Export game...) compile nothing: every shader the engine asked for while the
	 * editor ran is remembered (file, entry point, target, defines), compiled again optimised at export
	 * and written to files; the exported game reads those instead (UsePrecompiledShaders), so it starts
	 * faster and needs neither the HLSL nor the DXC DLLs.
	 */
	struct ShaderBlob
	{
		ComPtr<IDxcBlob> Blob;							// compiled now
		std::shared_ptr<std::vector<uint8_t>> Bytes;	// or read from an exported game's files

		bool IsValid() const { return Blob != nullptr || (Bytes != nullptr && !Bytes->empty()); }
		D3D12_SHADER_BYTECODE GetBytecode() const;
	};

	struct ShaderDefine
	{
		std::wstring Name;
		std::wstring Value;
	};

	/**
	 * Build: -O3 in Release, -Od with debug info in Debug. Light (-O1) and Unoptimised (-Od) in every
	 * build, for a shader the optimiser or a driver gets wrong (GrassRenderer falls back to them for the
	 * mesh path); an export then compiles it the same way.
	 */
	enum class ShaderOptimisation
	{
		Build,
		Light,
		Unoptimised,
	};
	const char* GetOptimisationName(ShaderOptimisation optimisation);	// "-O3/build", "-O1", "-Od"

	ShaderBlob CompileShader(const wchar_t* fileName, const wchar_t* entryPoint, const wchar_t* target, const std::vector<ShaderDefine>& defines = {},
		ShaderOptimisation optimisation = ShaderOptimisation::Build);

	/**
	 * Compiles a root signature written in HLSL syntax as a #define (macroName) in fileName, with the
	 * rootsig_1_1 target. Keeps the root signature next to the shaders that use it, in one language.
	 */
	ShaderBlob CompileRootSignature(const wchar_t* fileName, const wchar_t* macroName);

	/** Creates the root signature object from a blob made by CompileRootSignature. Null on failure. */
	ComPtr<ID3D12RootSignature> CreateRootSignature(ID3D12Device* device, const ShaderBlob& blob, const wchar_t* debugName);

	/** The folder the shaders are loaded from (found once at start-up, see ShaderCompiler.cpp). */
	const std::wstring& GetShaderDirectory();

	// ---- Exported games ----

	/** From now on, CompileShader and CompileRootSignature read precompiled files from folder instead. */
	void UsePrecompiledShaders(const std::wstring& folder);
	bool IsUsingPrecompiledShaders();

	/**
	 * Compiles every shader and root signature asked for since start-up again, optimised and without
	 * debug info (whatever this build is), and writes each to folder as <hash>.bin, with index.txt
	 * listing what each file is. Returns how many were written, or -1 if any failed (logged).
	 */
	int ExportCompiledShaders(const std::wstring& folder);
}
