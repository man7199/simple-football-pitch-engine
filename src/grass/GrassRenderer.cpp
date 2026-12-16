#include "grass/GrassRenderer.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"
#include "gpu/GpuProfiler.h"
#include "gpu/ShaderCompiler.h"
#include "gpu/UploadAllocator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace ge
{
	namespace
	{
		// Root parameter indices: the order of the parameters in RootSignatures.hlsli.
		constexpr UINT kRootFrame = 0;		// b0 FrameConstants
		constexpr UINT kRootGrass = 1;		// b1 GrassConstants
		constexpr UINT kRootPass = 2;		// b2 GrassPassConstants (root constants)
		constexpr UINT kRootBuffer0 = 3;	// u0..u5 (compute) or t0 (draw)
		constexpr UINT kRootMemory = 9;		// compute: descriptor table with the memory texture's SRV (t0)
		constexpr UINT kRootShadowDraw = 4;	// draw: descriptor table with the shadow map (t8)
		constexpr UINT kRootShadowMesh = 10;	// compute (mesh path): descriptor table with the shadow map (t8)

		// GRASS_MEMORY_ROOT_SIGNATURE
		constexpr UINT kMemoryRootConstants = 0;	// b0 GrassMemoryConstants
		constexpr UINT kMemoryRootStamps = 1;		// t0 GrassStamp[] (root SRV, upload memory)
		constexpr UINT kMemoryRootTexture = 2;		// u0 the memory texture (descriptor table)

		constexpr DXGI_FORMAT kMemoryFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

		// Which buffer each UAV register holds (compute root signature).
		constexpr UINT kUavCounters = 0;
		constexpr UINT kUavTileLists = 1;
		constexpr UINT kUavDispatchArgs = 2;
		constexpr UINT kUavDrawArgs = 3;
		constexpr UINT kUavNearBlades = 4;
		constexpr UINT kUavFarBlades = 5;

		ComPtr<ID3D12PipelineState> CreateComputePipeline(ID3D12Device* device, ID3D12RootSignature* rootSignature, const wchar_t* file, const wchar_t* entryPoint)
		{
			const ShaderBlob shader = CompileShader(file, entryPoint, L"cs_6_5");
			if (!shader.IsValid())
			{
				return nullptr;
			}

			D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
			desc.pRootSignature = rootSignature;
			desc.CS = shader.GetBytecode();

			ComPtr<ID3D12PipelineState> pipeline;
			if (FAILED(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipeline))))
			{
				GE_LOG("Compute pipeline creation failed");
				return nullptr;
			}
			pipeline->SetName(entryPoint);
			return pipeline;
		}

		/**
		 * One entry of a pipeline state stream. A mesh shader pipeline cannot be described with
		 * D3D12_GRAPHICS_PIPELINE_STATE_DESC (it has no fields for AS and MS), so it is built as a
		 * stream: a list of (type, value) pairs, each aligned to a pointer. Microsoft's d3dx12.h calls
		 * this CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT.
		 */
		template <typename T, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Type>
		struct alignas(void*) StreamSubobject
		{
			D3D12_PIPELINE_STATE_SUBOBJECT_TYPE SubobjectType = Type;
			T Value = {};
		};

		/** The mesh shader pipeline: everything not listed keeps D3D12's default. */
		struct MeshPipelineStream
		{
			StreamSubobject<ID3D12RootSignature*, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE> RootSignature;
			StreamSubobject<D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS> AmplificationShader;
			StreamSubobject<D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS> MeshShader;
			StreamSubobject<D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS> PixelShader;
			StreamSubobject<D3D12_BLEND_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND> Blend;
			StreamSubobject<UINT, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK> SampleMask;
			StreamSubobject<D3D12_RASTERIZER_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER> Rasterizer;
			StreamSubobject<D3D12_DEPTH_STENCIL_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL> DepthStencil;
			StreamSubobject<D3D12_RT_FORMAT_ARRAY, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS> RenderTargetFormats;
			StreamSubobject<DXGI_FORMAT, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT> DepthStencilFormat;
			StreamSubobject<DXGI_SAMPLE_DESC, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC> SampleDesc;
		};

		ComPtr<ID3D12CommandSignature> CreateCommandSignature(ID3D12Device* device, D3D12_INDIRECT_ARGUMENT_TYPE type, UINT byteStride, const wchar_t* name)
		{
			D3D12_INDIRECT_ARGUMENT_DESC argument = {};
			argument.Type = type;

			D3D12_COMMAND_SIGNATURE_DESC desc = {};
			desc.ByteStride = byteStride;
			desc.NumArgumentDescs = 1;
			desc.pArgumentDescs = &argument;

			// No root signature: these signatures only launch work, they do not change root arguments.
			ComPtr<ID3D12CommandSignature> signature;
			GE_CHECK_HR(device->CreateCommandSignature(&desc, nullptr, IID_PPV_ARGS(&signature)));
			signature->SetName(name);
			return signature;
		}
	}

	bool GrassRenderer::Initialize(GpuDevice& device)
	{
		m_MeshShadersSupported = device.GetFeatures().bMeshShaders;

		CreateBuffers(device);
		CreateMemory(device);

		ID3D12Device* d3d = device.GetDevice();
		m_DispatchSignature = CreateCommandSignature(d3d, D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH, sizeof(D3D12_DISPATCH_ARGUMENTS), L"Grass.DispatchSignature");
		m_DrawSignature = CreateCommandSignature(d3d, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, sizeof(D3D12_DRAW_ARGUMENTS), L"Grass.DrawSignature");
		if (m_MeshShadersSupported)
		{
			m_DispatchMeshSignature = CreateCommandSignature(d3d, D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH, sizeof(D3D12_DISPATCH_MESH_ARGUMENTS), L"Grass.DispatchMeshSignature");
		}

		return Reload(device);
	}

	void GrassRenderer::CreateBuffers(GpuDevice& device)
	{
		const shader::uint tilesX = m_Settings.GetTilesX();
		const shader::uint tilesY = m_Settings.GetTilesY();
		// Room for the pitch's tiles or the endless grid's, whichever is more, so either can be used
		// at any time without new buffers.
		const shader::uint endlessTiles = m_Settings.GetEndlessTiles();
		m_MaxTiles = std::max(tilesX * tilesY, endlessTiles * endlessTiles);

		// Laid out for the maximum number of LODs, so NumLods can change while running.
		const D3D12_RESOURCE_FLAGS uav = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		const D3D12_RESOURCE_STATES common = D3D12_RESOURCE_STATE_COMMON;
		m_Counters = device.CreateBuffer(GRASS_COUNTER_SIZE, uav, common, L"Grass.Counters");
		m_TileLists = device.CreateBuffer(sizeof(uint32_t) * (UINT64)GRASS_MAX_LODS * m_MaxTiles, uav, common, L"Grass.TileLists");
		m_DispatchArgs = device.CreateBuffer(GRASS_DISPATCH_ARGS_SIZE, uav, common, L"Grass.DispatchArgs");
		m_DrawArgs = device.CreateBuffer(GRASS_DRAW_ARGS_SIZE, uav, common, L"Grass.DrawArgs");

		m_NearCapacity = std::clamp(m_Settings.MaxBladesNear, 1024u, kMaxBladeCapacity);
		m_FarCapacity = std::clamp(m_Settings.MaxBladesFar, 1024u, kMaxBladeCapacity);
		CreateBladeBuffers(device);

		const D3D12_HEAP_PROPERTIES readbackHeap = gpu::HeapProperties(D3D12_HEAP_TYPE_READBACK);
		const D3D12_RESOURCE_DESC readbackDesc = gpu::BufferDesc(GRASS_COUNTER_SIZE * 2);
		GE_CHECK_HR(device.GetDevice()->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &readbackDesc,
			D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_StatsReadback)));
		m_StatsReadback->SetName(L"Grass.StatsReadback");

		GE_LOG("Grass: %u x %u tiles on the pitch, %u x %u on the endless field", tilesX, tilesY, endlessTiles, endlessTiles);
	}

	void GrassRenderer::CreateMemory(GpuDevice& device)
	{
		ID3D12Device* d3d = device.GetDevice();

		// Two heap slots, SRV then UAV. They are made even without the texture: the compute root
		// signature has the table, and a table must point at valid descriptors (a null SRV reads 0).
		DescriptorHeap& heap = device.GetShaderHeap();
		m_MemorySrv = heap.Allocate(2);
		m_MemoryUav = heap.GetHandle(m_MemorySrv.Index + 1);

		D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = kMemoryFormat;
		srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		srvDesc.Texture2D.MipLevels = 1;

		D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
		uavDesc.Format = kMemoryFormat;
		uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

		// UpdateMemoryCS reads and writes RGBA16F texels through a typed UAV. Loading from a typed UAV
		// of this format is optional in D3D12 (practically every desktop GPU of the last ten years has
		// it). Without it there is no memory; the grass works as before.
		D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
		bool typedLoads = SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options)))
			&& options.TypedUAVLoadAdditionalFormats;
		if (typedLoads)
		{
			D3D12_FEATURE_DATA_FORMAT_SUPPORT formatSupport = {};
			formatSupport.Format = kMemoryFormat;
			typedLoads = SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &formatSupport, sizeof(formatSupport)))
				&& (formatSupport.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) != 0;
		}
		if (!typedLoads)
		{
			GE_LOG("Grass memory: off (this GPU cannot load RGBA16F from a UAV)");
			d3d->CreateShaderResourceView(nullptr, &srvDesc, m_MemorySrv.Cpu);
			d3d->CreateUnorderedAccessView(nullptr, nullptr, &uavDesc, m_MemoryUav.Cpu);
			return;
		}

		m_MemoryResolution = std::clamp(m_Settings.MemoryResolution, 256u, 8192u);
		m_MemoryTexelSize = std::max(m_Settings.MemoryTexelSize, 0.5f);

		const D3D12_HEAP_PROPERTIES heapProperties = gpu::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
		const D3D12_RESOURCE_DESC desc = gpu::Texture2DDesc(kMemoryFormat, m_MemoryResolution, m_MemoryResolution, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
		GE_CHECK_HR(d3d->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&m_MemoryTexture)));
		m_MemoryTexture->SetName(L"Grass.Memory");
		m_MemoryState = D3D12_RESOURCE_STATE_COMMON;
		m_MemoryValid = false;

		d3d->CreateShaderResourceView(m_MemoryTexture.Get(), &srvDesc, m_MemorySrv.Cpu);
		d3d->CreateUnorderedAccessView(m_MemoryTexture.Get(), nullptr, &uavDesc, m_MemoryUav.Cpu);

		const double megabytes = (double)m_MemoryResolution * m_MemoryResolution * 8.0 / (1024.0 * 1024.0);
		GE_LOG("Grass memory: %u x %u texels of %.1f cm (a %.0f m window), %.0f MB", m_MemoryResolution, m_MemoryResolution,
			m_MemoryTexelSize, m_MemoryResolution * m_MemoryTexelSize / 100.0, megabytes);
	}

	void GrassRenderer::CreateBladeBuffers(GpuDevice& device)
	{
		const D3D12_RESOURCE_FLAGS uav = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		m_NearBlades = device.CreateBuffer(sizeof(shader::GrassBlade) * (UINT64)m_NearCapacity, uav, D3D12_RESOURCE_STATE_COMMON, L"Grass.NearBlades");
		m_FarBlades = device.CreateBuffer(sizeof(shader::GrassBlade) * (UINT64)m_FarCapacity, uav, D3D12_RESOURCE_STATE_COMMON, L"Grass.FarBlades");

		const double megabytes = (double)(sizeof(shader::GrassBlade) * ((UINT64)m_NearCapacity + m_FarCapacity)) / (1024.0 * 1024.0);
		GE_LOG("Grass: blade buffers %u near + %u far blades, %.0f MB", m_NearCapacity, m_FarCapacity, megabytes);
	}

	void GrassRenderer::ApplyPendingResize(GpuDevice& device)
	{
		if (m_PendingNearCapacity == 0 && m_PendingFarCapacity == 0)
		{
			return;
		}

		// Frames in flight may still read or write the old buffers.
		device.WaitForIdle();
		if (m_PendingNearCapacity != 0)
		{
			m_NearCapacity = m_PendingNearCapacity;
		}
		if (m_PendingFarCapacity != 0)
		{
			m_FarCapacity = m_PendingFarCapacity;
		}
		m_PendingNearCapacity = 0;
		m_PendingFarCapacity = 0;

		m_NearBlades.Reset();
		m_FarBlades.Reset();
		CreateBladeBuffers(device);
	}

	bool GrassRenderer::Reload(GpuDevice& device)
	{
		ID3D12Device* d3d = device.GetDevice();

		ComPtr<ID3D12RootSignature> computeRoot = CreateRootSignature(d3d, CompileRootSignature(L"RootSignatures.hlsli", L"GRASS_COMPUTE_ROOT_SIGNATURE"), L"Grass.ComputeRootSignature");
		ComPtr<ID3D12RootSignature> drawRoot = CreateRootSignature(d3d, CompileRootSignature(L"RootSignatures.hlsli", L"GRASS_DRAW_ROOT_SIGNATURE"), L"Grass.DrawRootSignature");
		if (!computeRoot || !drawRoot)
		{
			return false;
		}

		// ---- Memory update (only with the memory texture) ----
		ComPtr<ID3D12RootSignature> memoryRoot;
		ComPtr<ID3D12PipelineState> memoryUpdate;
		if (m_MemoryTexture)
		{
			memoryRoot = CreateRootSignature(d3d, CompileRootSignature(L"RootSignatures.hlsli", L"GRASS_MEMORY_ROOT_SIGNATURE"), L"Grass.MemoryRootSignature");
			memoryUpdate = memoryRoot ? CreateComputePipeline(d3d, memoryRoot.Get(), L"grass\\GrassMemory.hlsl", L"UpdateMemoryCS") : nullptr;
			if (!memoryUpdate)
			{
				return false;
			}
		}

		// ---- Compute pipelines ----
		ComPtr<ID3D12PipelineState> clearCounters = CreateComputePipeline(d3d, computeRoot.Get(), L"grass\\GrassCull.hlsl", L"ClearCountersCS");
		ComPtr<ID3D12PipelineState> cullTiles = CreateComputePipeline(d3d, computeRoot.Get(), L"grass\\GrassCull.hlsl", L"CullTilesCS");
		ComPtr<ID3D12PipelineState> buildDispatchArgs = CreateComputePipeline(d3d, computeRoot.Get(), L"grass\\GrassCull.hlsl", L"BuildDispatchArgsCS");
		ComPtr<ID3D12PipelineState> buildDrawArgs = CreateComputePipeline(d3d, computeRoot.Get(), L"grass\\GrassCull.hlsl", L"BuildDrawArgsCS");
		ComPtr<ID3D12PipelineState> generate = CreateComputePipeline(d3d, computeRoot.Get(), L"grass\\GrassGenerate.hlsl", L"GenerateBladesCS");
		if (!clearCounters || !cullTiles || !buildDispatchArgs || !buildDrawArgs || !generate)
		{
			return false;
		}

		// ---- Draw pipeline (compute path) ----
		const ShaderBlob vertexShader = CompileShader(L"grass\\GrassDraw.hlsl", L"MainVS", L"vs_6_5");
		const ShaderBlob pixelShader = CompileShader(L"grass\\GrassDraw.hlsl", L"MainPS", L"ps_6_5");
		if (!vertexShader.IsValid() || !pixelShader.IsValid())
		{
			return false;
		}

		D3D12_GRAPHICS_PIPELINE_STATE_DESC drawDesc = {};
		drawDesc.pRootSignature = drawRoot.Get();
		drawDesc.VS = vertexShader.GetBytecode();
		drawDesc.PS = pixelShader.GetBytecode();
		drawDesc.BlendState = gpu::OpaqueBlendDesc();
		drawDesc.SampleMask = 0xFFFFFFFFu;
		drawDesc.RasterizerState = gpu::RasterizerDesc(D3D12_CULL_MODE_NONE);	// blades are seen from both sides
		drawDesc.DepthStencilState = gpu::DepthStencilDesc(true, true);
		drawDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		drawDesc.NumRenderTargets = 1;
		drawDesc.RTVFormats[0] = GpuDevice::kBackBufferRtvFormat;
		drawDesc.DSVFormat = GpuDevice::kDepthFormat;
		drawDesc.SampleDesc.Count = GpuDevice::kMsaaSamples;

		ComPtr<ID3D12PipelineState> draw;
		if (const HRESULT result = d3d->CreateGraphicsPipelineState(&drawDesc, IID_PPV_ARGS(&draw)); FAILED(result))
		{
			GE_LOG("Grass draw pipeline creation failed (HRESULT 0x%08X)", (unsigned)result);
			return false;
		}
		draw->SetName(L"Grass.Draw");

		// The blades into the sun's shadow map: the same vertex shader, depth only.
		D3D12_GRAPHICS_PIPELINE_STATE_DESC shadowDesc = drawDesc;
		shadowDesc.PS = {};
		shadowDesc.RasterizerState = gpu::ShadowRasterizerDesc();
		shadowDesc.NumRenderTargets = 0;
		shadowDesc.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
		shadowDesc.SampleDesc.Count = 1;
		ComPtr<ID3D12PipelineState> shadowDraw;
		if (FAILED(d3d->CreateGraphicsPipelineState(&shadowDesc, IID_PPV_ARGS(&shadowDraw))))
		{
			GE_LOG("Grass shadow pipeline creation failed");
			return false;
		}
		shadowDraw->SetName(L"Grass.ShadowDraw");

		// ---- Mesh shader pipeline ----
		// Optional: if it fails, the compute path still works.
		ComPtr<ID3D12PipelineState> mesh;
		ComPtr<ID3D12PipelineState> shadowMesh;
		m_MeshPathNote.clear();
		if (m_MeshShadersSupported)
		{
			// The amplification and mesh shaders at several optimisation levels. Normally the first works.
			// On an RTX 5070 the driver refused the -O3 pair in Release with E_OUTOFMEMORY (0x8007000E)
			// while -Od worked; if the first fails, every other pair is tried once and logged, which shows
			// which shader the driver chokes on, and the first that works (in this order) is used.
			struct Variant
			{
				ShaderOptimisation Amplification;
				ShaderOptimisation Mesh;
			};
			const Variant variants[] = {
				{ ShaderOptimisation::Build, ShaderOptimisation::Build },
				{ ShaderOptimisation::Build, ShaderOptimisation::Light },
				{ ShaderOptimisation::Light, ShaderOptimisation::Build },
				{ ShaderOptimisation::Light, ShaderOptimisation::Light },
				{ ShaderOptimisation::Build, ShaderOptimisation::Unoptimised },
				{ ShaderOptimisation::Unoptimised, ShaderOptimisation::Build },
				{ ShaderOptimisation::Unoptimised, ShaderOptimisation::Unoptimised },
			};

			auto makeStream = [&](const ShaderBlob& amplification, const ShaderBlob& meshShader)
			{
				MeshPipelineStream stream;
				stream.RootSignature.Value = computeRoot.Get();
				stream.AmplificationShader.Value = amplification.GetBytecode();
				stream.MeshShader.Value = meshShader.GetBytecode();
				stream.PixelShader.Value = pixelShader.GetBytecode();
				stream.Blend.Value = gpu::OpaqueBlendDesc();
				stream.SampleMask.Value = 0xFFFFFFFFu;
				stream.Rasterizer.Value = gpu::RasterizerDesc(D3D12_CULL_MODE_NONE);
				stream.DepthStencil.Value = gpu::DepthStencilDesc(true, true);
				stream.RenderTargetFormats.Value.NumRenderTargets = 1;
				stream.RenderTargetFormats.Value.RTFormats[0] = GpuDevice::kBackBufferRtvFormat;
				stream.DepthStencilFormat.Value = GpuDevice::kDepthFormat;
				stream.SampleDesc.Value.Count = GpuDevice::kMsaaSamples;
				return stream;
			};

			bool firstFailed = false;
			for (const Variant& variant : variants)
			{
				const ShaderBlob amplificationShader = CompileShader(L"grass\\GrassMesh.hlsl", L"GrassAS", L"as_6_5", {}, variant.Amplification);
				const ShaderBlob meshShader = CompileShader(L"grass\\GrassMesh.hlsl", L"GrassMS", L"ms_6_5", {}, variant.Mesh);
				char name[96];
				std::snprintf(name, sizeof(name), "amplification %s + mesh %s", GetOptimisationName(variant.Amplification), GetOptimisationName(variant.Mesh));
				if (!amplificationShader.IsValid() || !meshShader.IsValid())
				{
					GE_LOG("Grass mesh path, %s: did not compile (see above)", name);
					firstFailed = true;
					continue;
				}

				MeshPipelineStream stream = makeStream(amplificationShader, meshShader);
				D3D12_PIPELINE_STATE_STREAM_DESC streamDesc = {};
				streamDesc.SizeInBytes = sizeof(stream);
				streamDesc.pPipelineStateSubobjectStream = &stream;
				ComPtr<ID3D12PipelineState> candidate;
				const HRESULT result = device.GetDevice2()->CreatePipelineState(&streamDesc, IID_PPV_ARGS(&candidate));
				if (FAILED(result))
				{
					// E_INVALIDARG (0x80070057): the runtime rejected it (-d3ddebug says why). E_OUTOFMEMORY
					// (0x8007000E) or E_FAIL (0x80004005): the driver could not compile it for this GPU.
					GE_LOG("Grass mesh path, %s: pipeline refused (HRESULT 0x%08X)", name, (unsigned)result);
					firstFailed = true;
					continue;
				}
				if (firstFailed)
				{
					GE_LOG("Grass mesh path, %s: works", name);
				}
				if (mesh)
				{
					continue;	// already have one: this try was only for the log
				}

				mesh = candidate;
				mesh->SetName(L"Grass.Mesh");
				if (firstFailed)
				{
					m_MeshPathNote = name;
				}

				// The same amplification and mesh shaders into the sun's shadow map: no pixel shader.
				MeshPipelineStream shadowStream = stream;
				shadowStream.PixelShader.Value = {};
				shadowStream.Rasterizer.Value = gpu::ShadowRasterizerDesc();
				shadowStream.RenderTargetFormats.Value = {};
				shadowStream.SampleDesc.Value.Count = 1;
				shadowStream.SampleDesc.Value.Quality = 0;
				streamDesc.SizeInBytes = sizeof(shadowStream);
				streamDesc.pPipelineStateSubobjectStream = &shadowStream;
				const HRESULT shadowResult = device.GetDevice2()->CreatePipelineState(&streamDesc, IID_PPV_ARGS(&shadowMesh));
				if (SUCCEEDED(shadowResult))
				{
					shadowMesh->SetName(L"Grass.ShadowMesh");
				}
				else
				{
					GE_LOG("Grass mesh path shadow pipeline refused (HRESULT 0x%08X); on the mesh path the grass casts no shadow", (unsigned)shadowResult);
					shadowMesh.Reset();
				}
				if (!firstFailed)
				{
					break;		// the normal case: the first pair worked, nothing to diagnose
				}
			}
			if (!mesh)
			{
				GE_LOG("Grass mesh shader path not available; only the compute path is");
			}
			else if (!m_MeshPathNote.empty())
			{
				GE_LOG("Grass mesh path: using %s (the -O3 pair was refused)", m_MeshPathNote.c_str());
			}
		}

		m_ComputeRootSignature = computeRoot;
		m_DrawRootSignature = drawRoot;
		m_MemoryRootSignature = memoryRoot;
		m_MemoryPipeline = memoryUpdate;
		m_ClearCountersPipeline = clearCounters;
		m_CullTilesPipeline = cullTiles;
		m_BuildDispatchArgsPipeline = buildDispatchArgs;
		m_BuildDrawArgsPipeline = buildDrawArgs;
		m_GeneratePipeline = generate;
		m_DrawPipeline = draw;
		m_MeshPipeline = mesh;
		m_ShadowDrawPipeline = shadowDraw;
		m_ShadowMeshPipeline = shadowMesh;
		if (!m_MeshPipeline)
		{
			m_Path = Path::Compute;
		}
		return true;
	}

	void GrassRenderer::Shutdown()
	{
		m_MemoryPipeline.Reset();
		m_MemoryRootSignature.Reset();
		m_MemoryTexture.Reset();
		m_ShadowMeshPipeline.Reset();
		m_ShadowDrawPipeline.Reset();
		m_MeshPipeline.Reset();
		m_DrawPipeline.Reset();
		m_GeneratePipeline.Reset();
		m_BuildDrawArgsPipeline.Reset();
		m_BuildDispatchArgsPipeline.Reset();
		m_CullTilesPipeline.Reset();
		m_ClearCountersPipeline.Reset();
		m_DrawRootSignature.Reset();
		m_ComputeRootSignature.Reset();
		m_DispatchSignature.Reset();
		m_DispatchMeshSignature.Reset();
		m_DrawSignature.Reset();
		m_StatsReadback.Reset();
		m_FarBlades.Reset();
		m_NearBlades.Reset();
		m_DrawArgs.Reset();
		m_DispatchArgs.Reset();
		m_TileLists.Reset();
		m_Counters.Reset();
	}

	D3D12_GPU_VIRTUAL_ADDRESS GrassRenderer::UploadConstants(UploadAllocator& upload, const DirectX::XMFLOAT4X4& projection, const FrameInputs& inputs)
	{
		// The per-blade frustum test widens the screen edges by the blade's size. A size in cm becomes a
		// clip-space offset through the projection's scale terms (which are about 1/tan(fov/2)).
		const float cullMargin = std::max({ 1.f, std::fabs(projection._11), std::fabs(projection._22) });

		shader::GrassConstants constants;
		m_Settings.ToConstants(constants, cullMargin);
		constants.MaxBladesNear = m_NearCapacity;
		constants.MaxBladesFar = m_FarCapacity;

		// LOD by size on screen: projection._22 is 1 / tan(fovY / 2). The LOD distances are tuned for
		// 60 degrees, where tan(30) = 0.577; a narrower field of view gives a scale below 1 (more detail).
		const float tanHalfFov = 1.f / std::max(std::fabs(projection._22), 0.0001f);
		constants.LodDistanceScale = std::clamp(tanHalfFov / 0.57735f, 0.1f, 4.f);

		// ---- Tile grid: the pitch, or the endless field around the camera ----
		m_EndlessActive = m_Settings.Endless || inputs.Endless;
		const float tileSize = std::max(m_Settings.TileSize, 1.f);
		if (m_EndlessActive)
		{
			// A square of whole tiles around the camera. It jumps a whole tile at a time, and the blades
			// are seeded by world tile (GridTileOffset), so the grass under it never changes.
			const uint32_t maxSide = (uint32_t)std::sqrt((double)m_MaxTiles);
			const uint32_t tiles = std::min(m_Settings.GetEndlessTiles(), maxSide);
			const float radius = 0.5f * (float)(tiles - 1) * tileSize;
			const int32_t originX = (int32_t)std::floor((inputs.CameraPosition.x - radius) / tileSize);
			const int32_t originY = (int32_t)std::floor((inputs.CameraPosition.y - radius) / tileSize);
			constants.Endless = 1;
			constants.TilesX = tiles;
			constants.TilesY = tiles;
			constants.GridTileOffset = { originX, originY };
			constants.GridMin = { (float)originX * tileSize, (float)originY * tileSize };
		}
		// The tile lists hold m_MaxTiles per LOD; never let a live settings change ask for more.
		constants.TilesY = std::min(constants.TilesY, std::max(m_MaxTiles / std::max(constants.TilesX, 1u), 1u));
		constants.MaxTiles = constants.TilesX * constants.TilesY;

		// ---- Dead zone (ENDLESS) ----
		constants.DeadZoneEnabled = inputs.DeadZone ? 1u : 0u;
		constants.DeadZoneNormal = { inputs.DeadZoneNormal.x, inputs.DeadZoneNormal.y };
		constants.DeadZoneDistance = inputs.DeadZoneDistance;

		// ---- Corridor (the endless field between stands) ----
		constants.CorridorSide = { inputs.CorridorSide.x, inputs.CorridorSide.y };
		constants.CorridorCentre = inputs.CorridorCentre;
		constants.CorridorHalfWidth = m_EndlessActive ? std::max(inputs.CorridorHalfWidth, 0.f) : 0.f;

		// ---- Memory window ----
		m_MemoryActiveThisFrame = m_MemoryTexture && m_MemoryPipeline && m_Settings.MemoryEnabled && m_Enabled;
		if (!m_MemoryActiveThisFrame)
		{
			m_MemoryValid = false;	// cleared when it comes back
		}
		else
		{
			// The window is centred on MemoryCenter, snapped to whole texels.
			const int32_t n = (int32_t)m_MemoryResolution;
			const float texel = m_MemoryTexelSize;
			const int32_t origin[2] = {
				(int32_t)std::floor(inputs.MemoryCenter.x / texel) - n / 2,
				(int32_t)std::floor(inputs.MemoryCenter.y / texel) - n / 2,
			};

			constants.MemoryEnabled = 1;
			// One texel in from every edge, so bilinear sampling never reaches across to the other side
			// of the ring.
			constants.MemoryWindowMin = { (float)(origin[0] + 1) * texel, (float)(origin[1] + 1) * texel };
			constants.MemoryWindowMax = { (float)(origin[0] + n - 1) * texel, (float)(origin[1] + n - 1) * texel };
			constants.MemoryInvWorldSize = 1.f / ((float)n * texel);

			shader::GrassMemoryConstants memory;
			memory.OriginTexel = { origin[0], origin[1] };
			memory.PreviousOriginTexel = m_MemoryValid ? shader::int2{ m_MemoryOrigin[0], m_MemoryOrigin[1] } : memory.OriginTexel;
			memory.Resolution = m_MemoryResolution;
			memory.TexelSize = texel;
			memory.DeltaTime = std::max(inputs.DeltaTime, 0.f);
			memory.PressRecoveryTime = std::max(m_Settings.PressRecoveryTime, 0.01f);
			memory.Clear = (!m_MemoryValid || inputs.ClearMemory || m_MemoryClearRequested) ? 1u : 0u;

			// This frame's stamps, read by the shader straight from upload memory (a root SRV).
			const size_t stampCount = inputs.Stamps != nullptr ? std::min<size_t>(inputs.Stamps->size(), GRASS_MAX_STAMPS) : 0;
			memory.StampCount = (shader::uint)stampCount;
			const UploadAllocator::Allocation stamps = upload.Allocate(sizeof(shader::GrassStamp) * std::max<size_t>(stampCount, 1));
			if (stampCount > 0)
			{
				std::memcpy(stamps.Cpu, inputs.Stamps->data(), sizeof(shader::GrassStamp) * stampCount);
			}
			m_MemoryStamps = stamps.Gpu;
			m_MemoryConstants = upload.PushConstants(memory);

			m_MemoryOrigin[0] = origin[0];
			m_MemoryOrigin[1] = origin[1];
			m_MemoryValid = true;
			m_MemoryClearRequested = false;
		}

		m_GrassConstants = upload.PushConstants(constants);
		return m_GrassConstants;
	}

	void GrassRenderer::RecordMemoryUpdate(ID3D12GraphicsCommandList6* commandList, GpuProfiler& profiler)
	{
		if (!m_MemoryTexture)
		{
			return;
		}

		if (m_MemoryActiveThisFrame)
		{
			GpuProfileScope scope(profiler, commandList, "Grass.Memory");

			if (m_MemoryState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
			{
				const D3D12_RESOURCE_BARRIER toUav = gpu::TransitionBarrier(m_MemoryTexture.Get(), m_MemoryState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				commandList->ResourceBarrier(1, &toUav);
			}

			commandList->SetComputeRootSignature(m_MemoryRootSignature.Get());
			commandList->SetPipelineState(m_MemoryPipeline.Get());
			commandList->SetComputeRootConstantBufferView(kMemoryRootConstants, m_MemoryConstants);
			commandList->SetComputeRootShaderResourceView(kMemoryRootStamps, m_MemoryStamps);
			commandList->SetComputeRootDescriptorTable(kMemoryRootTexture, m_MemoryUav.Gpu);
			const UINT groups = (m_MemoryResolution + GRASS_MEMORY_GROUP_SIZE - 1) / GRASS_MEMORY_GROUP_SIZE;
			commandList->Dispatch(groups, groups, 1);

			// From now on it is read (and filtered) by the compute and amplification shaders. The
			// transition also waits for the writes, so no extra UAV barrier is needed.
			const D3D12_RESOURCE_BARRIER toRead = gpu::TransitionBarrier(m_MemoryTexture.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kMemoryReadState);
			commandList->ResourceBarrier(1, &toRead);
			m_MemoryState = kMemoryReadState;
		}
		else if (m_MemoryState != kMemoryReadState)
		{
			// Not sampled this frame, but the descriptor table still points at it: keep it readable.
			const D3D12_RESOURCE_BARRIER toRead = gpu::TransitionBarrier(m_MemoryTexture.Get(), m_MemoryState, kMemoryReadState);
			commandList->ResourceBarrier(1, &toRead);
			m_MemoryState = kMemoryReadState;
		}
	}

	void GrassRenderer::BindComputeRoot(ID3D12GraphicsCommandList6* commandList, D3D12_GPU_VIRTUAL_ADDRESS frameConstants, bool graphics)
	{
		// The same root signature is used for compute passes and for the mesh shader pipeline, which is
		// a graphics pipeline, so the arguments are set on whichever side is in use.
		ID3D12Resource* uavs[6] = { m_Counters.Get(), m_TileLists.Get(), m_DispatchArgs.Get(), m_DrawArgs.Get(), m_NearBlades.Get(), m_FarBlades.Get() };
		if (graphics)
		{
			// The mesh path reads the dispatch arguments as INDIRECT_ARGUMENT while it runs, so that
			// register (unused by the mesh shaders) points at the draw arguments instead.
			uavs[kUavDispatchArgs] = m_DrawArgs.Get();

			commandList->SetGraphicsRootSignature(m_ComputeRootSignature.Get());
			commandList->SetGraphicsRootConstantBufferView(kRootFrame, frameConstants);
			commandList->SetGraphicsRootConstantBufferView(kRootGrass, m_GrassConstants);
			commandList->SetGraphicsRoot32BitConstant(kRootPass, 0, 0);
			commandList->SetGraphicsRoot32BitConstant(kRootPass, 0, 1);
			for (UINT i = 0; i < 6; ++i)
			{
				commandList->SetGraphicsRootUnorderedAccessView(kRootBuffer0 + i, uavs[i]->GetGPUVirtualAddress());
			}
			commandList->SetGraphicsRootDescriptorTable(kRootMemory, m_MemorySrv.Gpu);
		}
		else
		{
			commandList->SetComputeRootSignature(m_ComputeRootSignature.Get());
			commandList->SetComputeRootConstantBufferView(kRootFrame, frameConstants);
			commandList->SetComputeRootConstantBufferView(kRootGrass, m_GrassConstants);
			commandList->SetComputeRoot32BitConstant(kRootPass, 0, 0);
			commandList->SetComputeRoot32BitConstant(kRootPass, 0, 1);
			for (UINT i = 0; i < 6; ++i)
			{
				commandList->SetComputeRootUnorderedAccessView(kRootBuffer0 + i, uavs[i]->GetGPUVirtualAddress());
			}
			commandList->SetComputeRootDescriptorTable(kRootMemory, m_MemorySrv.Gpu);
		}
	}

	void GrassRenderer::RecordPrepare(ID3D12GraphicsCommandList6* commandList, GpuProfiler& profiler, D3D12_GPU_VIRTUAL_ADDRESS frameConstants)
	{
		if (!m_Enabled)
		{
			return;
		}

		// Footprints first: generation (compute here, amplification shaders later) reads the memory.
		RecordMemoryUpdate(commandList, profiler);

		const UINT lods = m_Settings.GetLodCount();
		// A UAV barrier with no resource: every UAV write before it finishes before any access after it.
		const D3D12_RESOURCE_BARRIER allUavWrites = gpu::UavBarrier(nullptr);

		{
			GpuProfileScope scope(profiler, commandList, "Grass.Cull");

			// Every buffer starts the frame in COMMON.
			const D3D12_RESOURCE_BARRIER toUav[] = {
				gpu::TransitionBarrier(m_Counters.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
				gpu::TransitionBarrier(m_TileLists.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
				gpu::TransitionBarrier(m_DispatchArgs.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
				gpu::TransitionBarrier(m_DrawArgs.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
				gpu::TransitionBarrier(m_NearBlades.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
				gpu::TransitionBarrier(m_FarBlades.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
			};
			commandList->ResourceBarrier((UINT)std::size(toUav), toUav);

			BindComputeRoot(commandList, frameConstants, false);

			commandList->SetPipelineState(m_ClearCountersPipeline.Get());
			commandList->Dispatch(1, 1, 1);
			commandList->ResourceBarrier(1, &allUavWrites);

			commandList->SetPipelineState(m_CullTilesPipeline.Get());
			commandList->Dispatch((m_MaxTiles + GRASS_TILE_GROUP_SIZE - 1) / GRASS_TILE_GROUP_SIZE, 1, 1);
			commandList->ResourceBarrier(1, &allUavWrites);

			commandList->SetPipelineState(m_BuildDispatchArgsPipeline.Get());
			commandList->Dispatch(1, 1, 1);

			// The dispatch arguments are read by ExecuteIndirect from now on.
			const D3D12_RESOURCE_BARRIER toIndirect[] = {
				gpu::TransitionBarrier(m_DispatchArgs.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT),
				allUavWrites,
			};
			commandList->ResourceBarrier((UINT)std::size(toIndirect), toIndirect);
		}

		if (m_Path != Path::Compute)
		{
			return;
		}

		{
			GpuProfileScope scope(profiler, commandList, "Grass.Generate");

			// One indirect dispatch per LOD; the LOD goes in as a root constant, the group counts come
			// from the GPU. Dispatches of different LODs may overlap: their appends use atomics.
			commandList->SetPipelineState(m_GeneratePipeline.Get());
			for (UINT lod = 0; lod < lods; ++lod)
			{
				commandList->SetComputeRoot32BitConstant(kRootPass, lod, 0);
				commandList->ExecuteIndirect(m_DispatchSignature.Get(), 1, m_DispatchArgs.Get(), GRASS_ARGS_GENERATE(lod), nullptr, 0);
			}
			commandList->ResourceBarrier(1, &allUavWrites);

			commandList->SetPipelineState(m_BuildDrawArgsPipeline.Get());
			commandList->Dispatch(1, 1, 1);

			// The draws read the blades as shader resources and the draw arguments as indirect arguments.
			const D3D12_RESOURCE_BARRIER toDraw[] = {
				gpu::TransitionBarrier(m_DrawArgs.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT),
				gpu::TransitionBarrier(m_NearBlades.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
				gpu::TransitionBarrier(m_FarBlades.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
			};
			commandList->ResourceBarrier((UINT)std::size(toDraw), toDraw);
		}
	}

	void GrassRenderer::RecordDraw(ID3D12GraphicsCommandList6* commandList, GpuProfiler& profiler, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
		D3D12_GPU_DESCRIPTOR_HANDLE shadowMap)
	{
		if (!m_Enabled)
		{
			return;
		}

		if (m_Path == Path::Compute)
		{
			GpuProfileScope scope(profiler, commandList, "Grass.Draw");

			commandList->SetGraphicsRootSignature(m_DrawRootSignature.Get());
			commandList->SetPipelineState(m_DrawPipeline.Get());
			commandList->SetGraphicsRootConstantBufferView(kRootFrame, frameConstants);
			commandList->SetGraphicsRootConstantBufferView(kRootGrass, m_GrassConstants);
			commandList->SetGraphicsRoot32BitConstant(kRootPass, 0, 0);
			commandList->SetGraphicsRootDescriptorTable(kRootShadowDraw, shadowMap);
			// Each instance is one blade, drawn as a triangle strip of 15 (near) or 7 (far) vertices.
			commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

			commandList->SetGraphicsRoot32BitConstant(kRootPass, 0, 1);	// bFarBlades = 0
			commandList->SetGraphicsRootShaderResourceView(kRootBuffer0, m_NearBlades->GetGPUVirtualAddress());
			commandList->ExecuteIndirect(m_DrawSignature.Get(), 1, m_DrawArgs.Get(), GRASS_ARGS_DRAW_NEAR, nullptr, 0);

			commandList->SetGraphicsRoot32BitConstant(kRootPass, 1, 1);	// bFarBlades = 1
			commandList->SetGraphicsRootShaderResourceView(kRootBuffer0, m_FarBlades->GetGPUVirtualAddress());
			commandList->ExecuteIndirect(m_DrawSignature.Get(), 1, m_DrawArgs.Get(), GRASS_ARGS_DRAW_FAR, nullptr, 0);
		}
		else if (m_MeshPipeline)
		{
			GpuProfileScope scope(profiler, commandList, "Grass.Mesh");

			BindComputeRoot(commandList, frameConstants, true);
			commandList->SetGraphicsRootDescriptorTable(kRootShadowMesh, shadowMap);
			commandList->SetPipelineState(m_MeshPipeline.Get());

			const UINT lods = m_Settings.GetLodCount();
			for (UINT lod = 0; lod < lods; ++lod)
			{
				commandList->SetGraphicsRoot32BitConstant(kRootPass, lod, 0);
				commandList->ExecuteIndirect(m_DispatchMeshSignature.Get(), 1, m_DispatchArgs.Get(), GRASS_ARGS_MESH(lod), nullptr, 0);
			}
		}
	}

	void GrassRenderer::RecordShadow(ID3D12GraphicsCommandList6* commandList, D3D12_GPU_VIRTUAL_ADDRESS shadowFrameConstants)
	{
		if (!m_Enabled)
		{
			return;
		}

		if (m_Path == Path::Compute)
		{
			if (!m_ShadowDrawPipeline)
			{
				return;
			}
			// The near blades only, already generated for this frame (RecordPrepare): the far blades are
			// too far for a shadow under one texel to matter, and there are many more of them.
			commandList->SetGraphicsRootSignature(m_DrawRootSignature.Get());
			commandList->SetPipelineState(m_ShadowDrawPipeline.Get());
			commandList->SetGraphicsRootConstantBufferView(kRootFrame, shadowFrameConstants);
			commandList->SetGraphicsRootConstantBufferView(kRootGrass, m_GrassConstants);
			commandList->SetGraphicsRoot32BitConstant(kRootPass, 0, 0);
			commandList->SetGraphicsRoot32BitConstant(kRootPass, 0, 1);	// bFarBlades = 0
			commandList->SetGraphicsRootShaderResourceView(kRootBuffer0, m_NearBlades->GetGPUVirtualAddress());
			commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
			commandList->ExecuteIndirect(m_DrawSignature.Get(), 1, m_DrawArgs.Get(), GRASS_ARGS_DRAW_NEAR, nullptr, 0);
		}
		else if (m_ShadowMeshPipeline)
		{
			// The blades are made again by the amplification shaders (nothing was stored), for the nearest
			// LODs only: the ones that hold the near blades.
			BindComputeRoot(commandList, shadowFrameConstants, true);
			commandList->SetPipelineState(m_ShadowMeshPipeline.Get());
			const UINT lods = m_Settings.GetLodCount();
			const UINT shadowLods = std::clamp((UINT)std::ceil(m_Settings.NearDetailLod), 1u, lods);
			for (UINT lod = 0; lod < shadowLods; ++lod)
			{
				commandList->SetGraphicsRoot32BitConstant(kRootPass, lod, 0);
				commandList->ExecuteIndirect(m_DispatchMeshSignature.Get(), 1, m_DispatchArgs.Get(), GRASS_ARGS_MESH(lod), nullptr, 0);
			}
		}
	}

	void GrassRenderer::RecordStatsReadback(ID3D12GraphicsCommandList6* commandList, UINT frameIndex)
	{
		if (!m_Enabled || frameIndex >= 2)
		{
			return;
		}

		const D3D12_RESOURCE_BARRIER toCopy = gpu::TransitionBarrier(m_Counters.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
		commandList->ResourceBarrier(1, &toCopy);
		commandList->CopyBufferRegion(m_StatsReadback.Get(), (UINT64)frameIndex * GRASS_COUNTER_SIZE, m_Counters.Get(), 0, GRASS_COUNTER_SIZE);
		m_StatsWritten[frameIndex] = true;
	}

	void GrassRenderer::ReadStats(UINT frameIndex)
	{
		if (frameIndex >= 2 || !m_StatsWritten[frameIndex])
		{
			return;
		}

		const SIZE_T first = (SIZE_T)frameIndex * GRASS_COUNTER_SIZE;
		const D3D12_RANGE readRange = { first, first + GRASS_COUNTER_SIZE };
		void* mapped = nullptr;
		if (FAILED(m_StatsReadback->Map(0, &readRange, &mapped)))
		{
			return;
		}

		uint32_t counters[GRASS_COUNTER_SIZE / 4];
		std::memcpy(counters, static_cast<const unsigned char*>(mapped) + first, GRASS_COUNTER_SIZE);
		const D3D12_RANGE noWrite = { 0, 0 };
		m_StatsReadback->Unmap(0, &noWrite);

		for (UINT lod = 0; lod < GRASS_MAX_LODS; ++lod)
		{
			m_Stats.TilesPerLod[lod] = counters[GRASS_COUNTER_TILES(lod) / 4];
		}
		m_Stats.NearBlades = counters[GRASS_COUNTER_NEAR / 4];
		m_Stats.FarBlades = counters[GRASS_COUNTER_FAR / 4];

		// ---- Did the blades fit? ----
		// The counters count every blade the generation wanted to store, also those past the end of the
		// buffer, which were dropped. Which ones get dropped depends on the order the GPU happened to run
		// the threads in, so it changes every frame: patches of grass flicker in and out. Grow the buffer
		// instead, with 30% headroom so it does not grow again for a small camera move. Only the compute
		// path stores blades; the mesh shader path keeps them on chip and has no such limit.
		if (m_Path == Path::Compute && m_Enabled)
		{
			auto wanted = [](uint32_t needed, uint32_t capacity) -> uint32_t
			{
				if (needed <= capacity || capacity >= kMaxBladeCapacity)
				{
					return 0;
				}
				const uint64_t withHeadroom = (uint64_t)needed * 13 / 10;
				const uint64_t rounded = (withHeadroom + 65535) / 65536 * 65536;
				return (uint32_t)std::min<uint64_t>(rounded, kMaxBladeCapacity);
			};
			m_PendingNearCapacity = std::max(m_PendingNearCapacity, wanted(m_Stats.NearBlades, m_NearCapacity));
			m_PendingFarCapacity = std::max(m_PendingFarCapacity, wanted(m_Stats.FarBlades, m_FarCapacity));
			m_BufferFull = m_Stats.NearBlades > kMaxBladeCapacity || m_Stats.FarBlades > kMaxBladeCapacity;
		}
		else
		{
			m_BufferFull = false;
		}
	}
}
