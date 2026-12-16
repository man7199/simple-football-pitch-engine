#pragma once

#include "gpu/D3D12Helpers.h"
#include "gpu/DescriptorHeap.h"
#include "gpu/UploadAllocator.h"

#include <dxgi1_6.h>
#include <string>

namespace ge
{
	/** What the GPU can do, checked once at start-up. */
	struct GpuFeatures
	{
		D3D_SHADER_MODEL ShaderModel = D3D_SHADER_MODEL_5_1;
		bool bWaveOps = false;		// wave intrinsics (WaveActiveCountBits, ...), shader model 6.0
		bool bMeshShaders = false;	// amplification + mesh shaders, shader model 6.5
	};

	/**
	 * The D3D12 device and everything that exists once per program: the command queue, the swap chain
	 * (the images shown in the window), the depth buffer, the descriptor heaps and the frame pacing.
	 *
	 * Frame pacing. The CPU records frame N+1 while the GPU is still drawing frame N. Everything the CPU
	 * writes per frame (command allocator, upload memory) therefore exists kFramesInFlight times. Before
	 * a slot is reused, BeginFrame waits on a fence until the GPU has finished the frame that last used
	 * it. A fence is a counter on the GPU timeline: the queue sets it to a value when it gets there, and
	 * the CPU can wait for that value.
	 *
	 * Depth uses "reversed Z": the near plane is 1 and the far plane 0. Floating point numbers are most
	 * precise near 0, and reversing puts that precision far away, where it is needed. So the depth
	 * buffer is cleared to 0 and the depth test is GREATER.
	 */
	class GpuDevice
	{
	public:
		static constexpr UINT kFramesInFlight = 2;
		static constexpr UINT kBackBufferCount = 3;
		static constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
		/** The render target view is sRGB, so shaders write linear colour and the hardware applies gamma. */
		static constexpr DXGI_FORMAT kBackBufferRtvFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
		/** A second view of the back buffer without the sRGB curve, for UI colours that are already sRGB (ImGui). */
		static constexpr DXGI_FORMAT kUiRtvFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
		static constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;

		/**
		 * The 3D scene is drawn into a multisampled (MSAA) colour and depth target, not straight into the
		 * back buffer. Each pixel keeps kMsaaSamples coverage samples, so a grass blade thinner than a
		 * pixel covers some of them instead of all or nothing, and the resolve averages them. Every
		 * pipeline that draws into the scene must use this sample count. 1 turns MSAA off.
		 */
		static constexpr UINT kMsaaSamples = 4;
		static constexpr DXGI_FORMAT kSceneFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
		/** Sky colour, linear. Also the scene target's optimised clear value: clear with exactly this. */
		static constexpr float kSceneClearColor[4] = { 0.30f, 0.48f, 0.78f, 1.f };
		static constexpr float kDepthClearValue = 0.f;	// reversed Z: 0 is far

		bool Initialize(HWND window, UINT width, UINT height, bool enableDebugLayer);
		void Shutdown();

		/** Recreates the swap chain images and the depth buffer at the new size. */
		void Resize(UINT width, UINT height);

		/**
		 * Waits until this frame slot is free, opens the command list, and turns the back buffer into a
		 * render target. Everything for the frame is recorded into the returned list.
		 */
		ID3D12GraphicsCommandList6* BeginFrame();

		/** Turns the back buffer back into a presentable image, submits the commands and presents. */
		void EndFrame(bool vsync);

		/** Blocks until the GPU has finished everything submitted so far. For resizing and shutdown only. */
		void WaitForIdle();

		/**
		 * Copies data into a buffer in GPU (default heap) memory, for data that is set once, like a mesh.
		 * Uses its own command list and waits for the copy to finish, so call it while loading, not per frame.
		 * The buffer ends up in finalState.
		 */
		void UploadBuffer(ID3D12Resource* destination, const void* data, UINT64 sizeInBytes, D3D12_RESOURCE_STATES finalState);

		/** Creates a buffer in GPU memory. Add D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS for buffers compute shaders write. */
		ComPtr<ID3D12Resource> CreateBuffer(UINT64 sizeInBytes, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES initialState, const wchar_t* debugName);

		ID3D12Device* GetDevice() const { return m_Device.Get(); }
		/** Device2 adds pipeline state streams, which mesh shader pipelines need. */
		ID3D12Device2* GetDevice2() const { return m_Device2.Get(); }
		ID3D12CommandQueue* GetQueue() const { return m_Queue.Get(); }
		/** CommandList6 adds DispatchMesh. */
		ID3D12GraphicsCommandList6* GetCommandList() const { return m_CommandList.Get(); }
		const GpuFeatures& GetFeatures() const { return m_Features; }
		/** The GPU's name (UTF-8), for reports. */
		const std::string& GetAdapterName() const { return m_AdapterName; }

		ID3D12Resource* GetBackBuffer() const { return m_BackBuffers[m_BackBufferIndex].Get(); }
		D3D12_CPU_DESCRIPTOR_HANDLE GetBackBufferRtv() const { return m_BackBufferRtvs[m_BackBufferIndex].Cpu; }
		D3D12_CPU_DESCRIPTOR_HANDLE GetBackBufferUiRtv() const { return m_BackBufferUiRtvs[m_BackBufferIndex].Cpu; }
		ID3D12Resource* GetDepthBuffer() const { return m_DepthBuffer.Get(); }
		D3D12_CPU_DESCRIPTOR_HANDLE GetDepthDsv() const { return m_DepthDsv.Cpu; }

		/** The multisampled scene colour target (stays in RENDER_TARGET state between frames). */
		D3D12_CPU_DESCRIPTOR_HANDLE GetSceneRtv() const { return m_SceneRtv.Cpu; }

		/**
		 * Averages the scene's samples and copies the result into the back buffer, which is left in
		 * RENDER_TARGET state for the UI. Call once per frame after the last 3D pass.
		 */
		void ResolveSceneToBackBuffer(ID3D12GraphicsCommandList* commandList);

		/** The heap every shader reads its textures and buffers from. Bound at the start of every frame. */
		DescriptorHeap& GetShaderHeap() { return m_ShaderHeap; }
		DescriptorHeap& GetDsvHeap() { return m_DsvHeap; }	// depth views of other passes (the shadow map)
		UploadAllocator& GetUploadAllocator() { return m_Upload; }

		UINT GetWidth() const { return m_Width; }
		UINT GetHeight() const { return m_Height; }
		/** Which of the kFramesInFlight slots this frame uses (0 or 1). */
		UINT GetFrameIndex() const { return m_FrameIndex; }
		/** Ticks used by GPU timestamps per second. */
		UINT64 GetTimestampFrequency() const { return m_TimestampFrequency; }

	private:
		void CreateSwapChainResources();
		void ReleaseSwapChainResources();
		void WaitForFenceValue(UINT64 value);

		ComPtr<IDXGIFactory6> m_Factory;
		ComPtr<IDXGIAdapter1> m_Adapter;
		std::string m_AdapterName;
		ComPtr<ID3D12Device> m_Device;
		ComPtr<ID3D12Device2> m_Device2;
		GpuFeatures m_Features;
		ComPtr<ID3D12CommandQueue> m_Queue;
		ComPtr<IDXGISwapChain3> m_SwapChain;
		ComPtr<ID3D12GraphicsCommandList6> m_CommandList;

		struct FrameContext
		{
			ComPtr<ID3D12CommandAllocator> Allocator;	// memory the command list records into
			UINT64 FenceValue = 0;						// GPU has finished this frame once the fence reaches it
		};
		FrameContext m_Frames[kFramesInFlight];
		UINT m_FrameIndex = 0;

		ComPtr<ID3D12Fence> m_Fence;
		UINT64 m_LastSignaledValue = 0;
		HANDLE m_FenceEvent = nullptr;

		ComPtr<ID3D12Resource> m_BackBuffers[kBackBufferCount];
		DescriptorHandle m_BackBufferRtvs[kBackBufferCount];
		DescriptorHandle m_BackBufferUiRtvs[kBackBufferCount];
		UINT m_BackBufferIndex = 0;

		ComPtr<ID3D12Resource> m_DepthBuffer;
		DescriptorHandle m_DepthDsv;

		ComPtr<ID3D12Resource> m_SceneColor;	// kMsaaSamples per pixel
		ComPtr<ID3D12Resource> m_SceneResolved;	// one sample per pixel; then copied to the back buffer
		DescriptorHandle m_SceneRtv;

		DescriptorHeap m_RtvHeap;
		DescriptorHeap m_DsvHeap;
		DescriptorHeap m_ShaderHeap;
		UploadAllocator m_Upload;

		UINT m_Width = 0;
		UINT m_Height = 0;
		bool m_TearingSupported = false;	// lets "vsync off" really run uncapped
		UINT64 m_TimestampFrequency = 1;
	};
}
