#pragma once

#include "gpu/D3D12Helpers.h"
#include "grass/GrassSettings.h"

#include "gpu/DescriptorHeap.h"

#include <DirectXMath.h>
#include <string>
#include <vector>

namespace ge
{
	class GpuDevice;
	class GpuProfiler;
	class UploadAllocator;

	/**
	 * The GPU-driven grass field. The CPU records the same handful of commands every frame and never
	 * learns how many tiles or blades there are: every count lives in GPU memory and is consumed by
	 * ExecuteIndirect.
	 *
	 * Every frame (RecordPrepare, outside the render pass):
	 *   ClearCountersCS -> CullTilesCS (one thread per tile: frustum, distance, LOD, append to a list)
	 *   -> BuildDispatchArgsCS (thread groups per LOD)
	 * Compute path, also in RecordPrepare:
	 *   GenerateBladesCS x LODs (ExecuteIndirect dispatch) -> BuildDrawArgsCS
	 * Then RecordDraw, inside the render pass:
	 *   compute path: 2 x ExecuteIndirect(draw), near and far blades, vertex + pixel shader
	 *   mesh path:    ExecuteIndirect(DispatchMesh) x LODs; blades are generated in the amplification
	 *                 shader and drawn by the mesh shader without ever being written to memory.
	 *
	 * Resource states: all buffers start each frame in COMMON (buffers decay back to COMMON when a
	 * command list finishes) and are moved to UNORDERED_ACCESS, then to INDIRECT_ARGUMENT or shader
	 * resource before they are read that way. RecordPrepare and RecordDraw place those barriers.
	 *
	 * Endless field: the tile grid (GrassConstants::GridMin) follows the camera in whole tiles, and every
	 * blade is seeded by its world tile, so the grass is the same wherever the grid happens to be. The
	 * tile lists are sized for the larger of the pitch and the endless grid, so switching costs nothing.
	 *
	 * Memory (footprints, ball tracks, wear): one RGBA16F texture, a ring buffer around the player.
	 * World texel w lives at texel (w mod resolution), so as the window follows the player nothing is
	 * copied: UpdateMemoryCS empties the texels that changed hands and generation samples it with a WRAP
	 * sampler. A texture (not a buffer) because it is sampled with filtering, so unlike the buffers it is
	 * bound through two descriptor heap slots (SRV for generation, UAV for the update). Textures do not
	 * decay to COMMON, so its state is tracked: UNORDERED_ACCESS while it is updated, then
	 * kMemoryReadState for the compute and amplification shaders that read it.
	 */
	class GrassRenderer
	{
	public:
		enum class Path
		{
			Compute,		// compute shader writes blades, vertex shader draws them
			MeshShader		// amplification + mesh shader, no blade buffer
		};

		struct Stats
		{
			uint32_t TilesPerLod[GRASS_MAX_LODS] = {};
			uint32_t NearBlades = 0;
			uint32_t FarBlades = 0;
		};

		/** What the frame needs from the rest of the program: where the camera and the player are, the game's wishes. */
		struct FrameInputs
		{
			DirectX::XMFLOAT3 CameraPosition = { 0.f, 0.f, 0.f };	// the culling camera: the endless grid centres on it
			DirectX::XMFLOAT2 MemoryCenter = { 0.f, 0.f };			// the memory window's centre (the player, or ahead of him)
			bool Endless = false;									// the game wants the endless field (ENDLESS, endless free play)
			bool DeadZone = false;
			DirectX::XMFLOAT2 DeadZoneNormal = { 1.f, 0.f };		// unit run direction
			float DeadZoneDistance = 0.f;							// dead where dot(p, normal) < this
			// The endless field between stands: grass only where |dot(p, CorridorSide) - CorridorCentre| <=
			// CorridorHalfWidth. 0 width: no corridor (grass on every side).
			DirectX::XMFLOAT2 CorridorSide = { 0.f, 1.f };			// unit
			float CorridorCentre = 0.f;
			float CorridorHalfWidth = 0.f;
			bool ClearMemory = false;								// forget every footprint (a new run)
			float DeltaTime = 0.f;									// 0 while the game is paused: footprints do not fade
			const std::vector<shader::GrassStamp>* Stamps = nullptr;	// this frame's marks, at most GRASS_MAX_STAMPS
		};

		bool Initialize(GpuDevice& device);
		void Shutdown();

		/** Recompiles every grass shader. Keeps the old pipelines if anything fails to compile. */
		bool Reload(GpuDevice& device);

		const GrassSettings& GetSettings() const { return m_Settings; }

		/**
		 * For the editor. Everything that goes into the constant buffer takes effect on the next frame.
		 * The layout fields (field size, tile size, blades per tile, LOD count, buffer capacities) size
		 * the GPU buffers at start-up, so changing them here has no effect.
		 */
		GrassSettings& EditSettings() { return m_Settings; }

		void SetPath(Path path) { m_Path = (path == Path::MeshShader && !m_MeshShadersSupported) ? Path::Compute : path; }
		Path GetPath() const { return m_Path; }
		bool IsMeshShaderPathAvailable() const { return m_MeshShadersSupported && m_MeshPipeline; }
		bool IsMeshShaderSupported() const { return m_MeshShadersSupported; }
		/** "" normally; how the mesh path's shaders had to be compiled if the optimised ones were refused. */
		const char* GetMeshPathNote() const { return m_MeshPathNote.c_str(); }

		void SetEnabled(bool enabled) { m_Enabled = enabled; }
		bool IsEnabled() const { return m_Enabled; }

		/**
		 * Writes this frame's grass constants (and the memory update's constants and stamps) into upload
		 * memory and returns the grass constants' address (b1). The ground pass reads them too.
		 * projection is the camera's projection matrix (for the cull margin).
		 */
		D3D12_GPU_VIRTUAL_ADDRESS UploadConstants(UploadAllocator& upload, const DirectX::XMFLOAT4X4& projection, const FrameInputs& inputs);

		/** The endless grid is in use this frame (the setting, or the game asked for it). */
		bool IsEndlessActive() const { return m_EndlessActive; }
		/** The memory texture exists (the GPU can load and store RGBA16F in a compute shader). */
		bool IsMemoryAvailable() const { return m_MemoryTexture != nullptr; }
		/** Forgets every footprint on the next frame (the editor's button). */
		void RequestMemoryClear() { m_MemoryClearRequested = true; }

		/** Culling and, on the compute path, blade generation. Record before the render pass. */
		void RecordPrepare(ID3D12GraphicsCommandList6* commandList, GpuProfiler& profiler, D3D12_GPU_VIRTUAL_ADDRESS frameConstants);

		/** Draws the grass into the bound render target and depth buffer. shadowMap: ShadowPass::GetSrvTable. */
		void RecordDraw(ID3D12GraphicsCommandList6* commandList, GpuProfiler& profiler, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
			D3D12_GPU_DESCRIPTOR_HANDLE shadowMap);

		/**
		 * Draws the near blades into the bound shadow cascade (depth only). shadowFrameConstants are the
		 * frame's constants with the cascade's ViewProjection: the blades are the ones the camera sees
		 * (culling and LOD still use the camera), drawn from the sun. Record after RecordPrepare.
		 */
		void RecordShadow(ID3D12GraphicsCommandList6* commandList, D3D12_GPU_VIRTUAL_ADDRESS shadowFrameConstants);

		/** Copies this frame's counters to the readback buffer. Record after RecordDraw. */
		void RecordStatsReadback(ID3D12GraphicsCommandList6* commandList, UINT frameIndex);

		/** Reads the counters of the frame that last used this slot. Call after GpuDevice::BeginFrame. */
		void ReadStats(UINT frameIndex);
		const Stats& GetStats() const { return m_Stats; }

		/**
		 * The blade buffers' current sizes, in blades. They start at GrassSettings::MaxBladesNear / Far
		 * and grow when ReadStats sees that more blades were generated than fit (see ApplyPendingResize).
		 */
		uint32_t GetNearCapacity() const { return m_NearCapacity; }
		uint32_t GetFarCapacity() const { return m_FarCapacity; }

		/** True when the last frame needed more room than even the largest allowed buffers: blades are missing. */
		bool IsBladeBufferFull() const { return m_BufferFull; }

		/**
		 * Grows the blade buffers if the last statistics asked for it. Waits for the GPU to finish (the
		 * old buffers may still be in use), so call it outside a frame, before GpuDevice::BeginFrame.
		 * Rare: only after a settings change that adds many blades.
		 */
		void ApplyPendingResize(GpuDevice& device);

		/** Upper limit for each blade buffer: 8 million blades, 384 MB. */
		static constexpr uint32_t kMaxBladeCapacity = 8u * 1024u * 1024u;

	private:
		void CreateBuffers(GpuDevice& device);
		void CreateMemory(GpuDevice& device);
		void RecordMemoryUpdate(ID3D12GraphicsCommandList6* commandList, GpuProfiler& profiler);
		void CreateBladeBuffers(GpuDevice& device);
		void BindComputeRoot(ID3D12GraphicsCommandList6* commandList, D3D12_GPU_VIRTUAL_ADDRESS frameConstants, bool graphics);

		GrassSettings m_Settings;
		Path m_Path = Path::Compute;
		bool m_Enabled = true;
		bool m_MeshShadersSupported = false;
		std::string m_MeshPathNote;
		uint32_t m_MaxTiles = 0;

		uint32_t m_NearCapacity = 0;
		uint32_t m_FarCapacity = 0;
		uint32_t m_PendingNearCapacity = 0;	// 0 = no change wanted
		uint32_t m_PendingFarCapacity = 0;
		bool m_BufferFull = false;

		D3D12_GPU_VIRTUAL_ADDRESS m_GrassConstants = 0;
		bool m_EndlessActive = false;

		// ---- Memory (ring-buffer texture) ----
		ComPtr<ID3D12Resource> m_MemoryTexture;			// RGBA16F, resolution x resolution
		D3D12_RESOURCE_STATES m_MemoryState = D3D12_RESOURCE_STATE_COMMON;
		/**
		 * Readable by every shader stage, not only NON_PIXEL. Only compute and amplification shaders
		 * sample it, but the mesh path binds the compute root signature on the graphics side, where the
		 * debug layer checks a table visible to ALL stages against both pixel and non-pixel reads at
		 * bind time (#538 INVALID_SUBRESOURCE_STATE when M is pressed). Its visibility cannot be narrowed:
		 * compute shaders only see root parameters with visibility ALL.
		 */
		static constexpr D3D12_RESOURCE_STATES kMemoryReadState = (D3D12_RESOURCE_STATES)(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		DescriptorHandle m_MemorySrv;					// shader heap: SRV, then UAV in the next slot
		DescriptorHandle m_MemoryUav;
		uint32_t m_MemoryResolution = 0;
		float m_MemoryTexelSize = 5.f;
		int32_t m_MemoryOrigin[2] = { 0, 0 };			// world texel of the window's corner
		bool m_MemoryValid = false;						// false until the first update (then it is cleared)
		bool m_MemoryClearRequested = false;
		bool m_MemoryActiveThisFrame = false;
		D3D12_GPU_VIRTUAL_ADDRESS m_MemoryConstants = 0;
		D3D12_GPU_VIRTUAL_ADDRESS m_MemoryStamps = 0;
		ComPtr<ID3D12RootSignature> m_MemoryRootSignature;
		ComPtr<ID3D12PipelineState> m_MemoryPipeline;

		// ---- GPU buffers ----
		ComPtr<ID3D12Resource> m_Counters;		// tiles per LOD, blades appended
		ComPtr<ID3D12Resource> m_TileLists;		// GRASS_MAX_LODS x MaxTiles packed tile coordinates
		ComPtr<ID3D12Resource> m_DispatchArgs;	// thread groups per LOD, compute and mesh path
		ComPtr<ID3D12Resource> m_DrawArgs;		// instance counts of the two draws
		ComPtr<ID3D12Resource> m_NearBlades;	// GrassBlade[m_NearCapacity]
		ComPtr<ID3D12Resource> m_FarBlades;		// GrassBlade[m_FarCapacity]
		ComPtr<ID3D12Resource> m_StatsReadback;	// counters copied back for the CPU, one copy per frame in flight
		bool m_StatsWritten[2] = {};

		// ---- Pipelines ----
		ComPtr<ID3D12RootSignature> m_ComputeRootSignature;	// also used by the mesh shader pipeline
		ComPtr<ID3D12RootSignature> m_DrawRootSignature;
		ComPtr<ID3D12PipelineState> m_ClearCountersPipeline;
		ComPtr<ID3D12PipelineState> m_CullTilesPipeline;
		ComPtr<ID3D12PipelineState> m_BuildDispatchArgsPipeline;
		ComPtr<ID3D12PipelineState> m_BuildDrawArgsPipeline;
		ComPtr<ID3D12PipelineState> m_GeneratePipeline;
		ComPtr<ID3D12PipelineState> m_DrawPipeline;
		ComPtr<ID3D12PipelineState> m_MeshPipeline;
		ComPtr<ID3D12PipelineState> m_ShadowDrawPipeline;	// compute path, into the shadow map
		ComPtr<ID3D12PipelineState> m_ShadowMeshPipeline;	// mesh path, into the shadow map (may be missing)

		// ---- ExecuteIndirect command signatures: what one indirect argument record means ----
		ComPtr<ID3D12CommandSignature> m_DispatchSignature;
		ComPtr<ID3D12CommandSignature> m_DispatchMeshSignature;
		ComPtr<ID3D12CommandSignature> m_DrawSignature;

		Stats m_Stats;
	};
}
