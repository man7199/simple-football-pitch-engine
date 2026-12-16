#include "gpu/GpuDevice.h"

#include <iterator>

#include "core/Log.h"

namespace ge
{
	bool GpuDevice::Initialize(HWND window, UINT width, UINT height, bool enableDebugLayer)
	{
		m_Width = width;
		m_Height = height;

		// ---- Debug layer ----
		// Checks every D3D12 call and prints mistakes (wrong resource state, missing barrier, ...) to
		// the Output window. Slow, so only in Debug builds. It must be on before the device is created.
		UINT factoryFlags = 0;
		if (enableDebugLayer)
		{
			ComPtr<ID3D12Debug> debug;
			if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
			{
				debug->EnableDebugLayer();
				factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
				GE_LOG("D3D12 debug layer on");
			}
			else
			{
				GE_LOG("D3D12 debug layer not available (install 'Graphics Tools' in Windows optional features)");
			}
		}

		GE_CHECK_HR(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_Factory)));

		// ---- Adapter (GPU) ----
		// Ask for the most powerful one first, so laptops pick the dedicated GPU.
		for (UINT index = 0; ; ++index)
		{
			ComPtr<IDXGIAdapter1> adapter;
			if (m_Factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) == DXGI_ERROR_NOT_FOUND)
			{
				break;
			}

			DXGI_ADAPTER_DESC1 desc;
			adapter->GetDesc1(&desc);
			if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
			{
				continue;	// skip the "Microsoft Basic Render Driver"
			}

			if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_Device))))
			{
				m_Adapter = adapter;
				char name[128] = {};
				WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name) - 1, nullptr, nullptr);
				GE_LOG("GPU: %s (%llu MB video memory)", name, (unsigned long long)(desc.DedicatedVideoMemory >> 20));
				m_AdapterName = name;
				break;
			}
		}
		if (!m_Device)
		{
			GE_LOG("No GPU with D3D12 feature level 12_0 found");
			return false;
		}
		m_Device->SetName(L"GpuDevice");
		GE_CHECK_HR(m_Device.As(&m_Device2));

		// ---- Features ----
		// Ask for the highest shader model we know about; the driver lowers it to what it supports.
		D3D12_FEATURE_DATA_SHADER_MODEL shaderModel = { D3D_SHADER_MODEL_6_6 };
		if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))))
		{
			m_Features.ShaderModel = shaderModel.HighestShaderModel;
		}
		D3D12_FEATURE_DATA_D3D12_OPTIONS1 options1 = {};
		if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &options1, sizeof(options1))))
		{
			m_Features.bWaveOps = options1.WaveOps == TRUE;
		}
		D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
		if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))))
		{
			m_Features.bMeshShaders = options7.MeshShaderTier != D3D12_MESH_SHADER_TIER_NOT_SUPPORTED
				&& m_Features.ShaderModel >= D3D_SHADER_MODEL_6_5;
		}
		GE_LOG("Shader model %d.%d, wave ops %s, mesh shaders %s",
			(int)(m_Features.ShaderModel >> 4), (int)(m_Features.ShaderModel & 0xF),
			m_Features.bWaveOps ? "yes" : "no", m_Features.bMeshShaders ? "yes" : "no");
		if (m_Features.ShaderModel < D3D_SHADER_MODEL_6_5 || !m_Features.bWaveOps)
		{
			GE_LOG("This engine needs shader model 6.5 and wave ops (any D3D12 GPU from 2019 on, with a current driver)");
			return false;
		}

		// With the debug layer on, stop in the debugger on errors instead of only printing them.
		if (enableDebugLayer)
		{
			ComPtr<ID3D12InfoQueue> infoQueue;
			if (SUCCEEDED(m_Device.As(&infoQueue)))
			{
				infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
				infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
			}
		}

		// ---- Command queue ----
		// A DIRECT queue runs every kind of work: draws, compute dispatches and copies.
		D3D12_COMMAND_QUEUE_DESC queueDesc = {};
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		GE_CHECK_HR(m_Device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_Queue)));
		m_Queue->SetName(L"DirectQueue");
		GE_CHECK_HR(m_Queue->GetTimestampFrequency(&m_TimestampFrequency));

		// ---- Swap chain ----
		BOOL allowTearing = FALSE;
		ComPtr<IDXGIFactory5> factory5;
		if (SUCCEEDED(m_Factory.As(&factory5)))
		{
			factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing));
		}
		m_TearingSupported = allowTearing == TRUE;

		DXGI_SWAP_CHAIN_DESC1 swapDesc = {};
		swapDesc.Width = width;
		swapDesc.Height = height;
		swapDesc.Format = kBackBufferFormat;
		swapDesc.SampleDesc.Count = 1;
		swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		swapDesc.BufferCount = kBackBufferCount;
		swapDesc.Scaling = DXGI_SCALING_STRETCH;
		swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;	// the modern "flip model", required for D3D12
		swapDesc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
		swapDesc.Flags = m_TearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

		ComPtr<IDXGISwapChain1> swapChain1;
		GE_CHECK_HR(m_Factory->CreateSwapChainForHwnd(m_Queue.Get(), window, &swapDesc, nullptr, nullptr, &swapChain1));
		GE_CHECK_HR(swapChain1.As(&m_SwapChain));
		// The engine handles full screen itself (later); stop DXGI from doing it on Alt+Enter.
		m_Factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);

		// ---- Descriptor heaps ----
		m_RtvHeap.Initialize(m_Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 64, false, L"RtvHeap");
		m_DsvHeap.Initialize(m_Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 16, false, L"DsvHeap");
		m_ShaderHeap.Initialize(m_Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4096, true, L"ShaderHeap");

		for (UINT i = 0; i < kBackBufferCount; ++i)
		{
			m_BackBufferRtvs[i] = m_RtvHeap.Allocate();
			m_BackBufferUiRtvs[i] = m_RtvHeap.Allocate();
		}
		m_DepthDsv = m_DsvHeap.Allocate();
		m_SceneRtv = m_RtvHeap.Allocate();

		// ---- Per-frame command allocators, the command list, the fence ----
		for (UINT i = 0; i < kFramesInFlight; ++i)
		{
			GE_CHECK_HR(m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_Frames[i].Allocator)));
		}
		GE_CHECK_HR(m_Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_Frames[0].Allocator.Get(), nullptr, IID_PPV_ARGS(&m_CommandList)));
		m_CommandList->SetName(L"FrameCommandList");
		GE_CHECK_HR(m_CommandList->Close());	// created open; BeginFrame opens it again

		GE_CHECK_HR(m_Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_Fence)));
		m_FenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		GE_ASSERT(m_FenceEvent != nullptr, "CreateEvent failed");

		// 4 MB of per-frame upload memory for constants: far more than needed for now.
		m_Upload.Initialize(m_Device.Get(), 4 * 1024 * 1024, kFramesInFlight);

		CreateSwapChainResources();
		return true;
	}

	void GpuDevice::Shutdown()
	{
		if (!m_Device)
		{
			return;
		}
		WaitForIdle();
		ReleaseSwapChainResources();
		m_Upload.Shutdown();
		m_ShaderHeap.Shutdown();
		m_DsvHeap.Shutdown();
		m_RtvHeap.Shutdown();
		if (m_FenceEvent != nullptr)
		{
			CloseHandle(m_FenceEvent);
			m_FenceEvent = nullptr;
		}
		m_Fence.Reset();
		m_CommandList.Reset();
		for (FrameContext& frame : m_Frames)
		{
			frame.Allocator.Reset();
		}
		m_SwapChain.Reset();
		m_Queue.Reset();
		m_Device2.Reset();
		m_Device.Reset();
		m_Adapter.Reset();
		m_Factory.Reset();
	}

	void GpuDevice::CreateSwapChainResources()
	{
		for (UINT i = 0; i < kBackBufferCount; ++i)
		{
			GE_CHECK_HR(m_SwapChain->GetBuffer(i, IID_PPV_ARGS(&m_BackBuffers[i])));
			m_BackBuffers[i]->SetName(L"BackBuffer");

			D3D12_RENDER_TARGET_VIEW_DESC rtvDesc = {};
			rtvDesc.Format = kBackBufferRtvFormat;
			rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
			m_Device->CreateRenderTargetView(m_BackBuffers[i].Get(), &rtvDesc, m_BackBufferRtvs[i].Cpu);

			// The same image without the sRGB conversion, for the UI (see ImGuiLayer).
			rtvDesc.Format = kUiRtvFormat;
			m_Device->CreateRenderTargetView(m_BackBuffers[i].Get(), &rtvDesc, m_BackBufferUiRtvs[i].Cpu);
		}
		m_BackBufferIndex = m_SwapChain->GetCurrentBackBufferIndex();

		// Depth buffer at the window size, multisampled like the scene colour. The clear value given here
		// lets the driver clear it fastest.
		const D3D12_HEAP_PROPERTIES heap = gpu::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
		D3D12_RESOURCE_DESC depthDesc = gpu::Texture2DDesc(kDepthFormat, m_Width, m_Height, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
		depthDesc.SampleDesc.Count = kMsaaSamples;
		D3D12_CLEAR_VALUE clear = {};
		clear.Format = kDepthFormat;
		clear.DepthStencil.Depth = kDepthClearValue;
		GE_CHECK_HR(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &depthDesc,
			D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear, IID_PPV_ARGS(&m_DepthBuffer)));
		m_DepthBuffer->SetName(L"DepthBuffer");

		D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
		dsvDesc.Format = kDepthFormat;
		dsvDesc.ViewDimension = kMsaaSamples > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
		m_Device->CreateDepthStencilView(m_DepthBuffer.Get(), &dsvDesc, m_DepthDsv.Cpu);

		// ---- Scene colour (MSAA) and the single-sample image it resolves into ----
		D3D12_RESOURCE_DESC sceneDesc = gpu::Texture2DDesc(kSceneFormat, m_Width, m_Height, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
		sceneDesc.SampleDesc.Count = kMsaaSamples;
		D3D12_CLEAR_VALUE sceneClear = {};
		sceneClear.Format = kSceneFormat;
		for (int i = 0; i < 4; ++i)
		{
			sceneClear.Color[i] = kSceneClearColor[i];
		}
		GE_CHECK_HR(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &sceneDesc,
			D3D12_RESOURCE_STATE_RENDER_TARGET, &sceneClear, IID_PPV_ARGS(&m_SceneColor)));
		m_SceneColor->SetName(L"SceneColor");

		D3D12_RENDER_TARGET_VIEW_DESC sceneRtvDesc = {};
		sceneRtvDesc.Format = kSceneFormat;
		sceneRtvDesc.ViewDimension = kMsaaSamples > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
		m_Device->CreateRenderTargetView(m_SceneColor.Get(), &sceneRtvDesc, m_SceneRtv.Cpu);

		if (kMsaaSamples > 1)
		{
			const D3D12_RESOURCE_DESC resolvedDesc = gpu::Texture2DDesc(kSceneFormat, m_Width, m_Height);
			GE_CHECK_HR(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resolvedDesc,
				D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr, IID_PPV_ARGS(&m_SceneResolved)));
			m_SceneResolved->SetName(L"SceneResolved");
		}
	}

	void GpuDevice::ResolveSceneToBackBuffer(ID3D12GraphicsCommandList* commandList)
	{
		// Why two steps: ResolveSubresource needs identical formats on both sides, and the back buffer
		// is UNORM (flip-model swap chains cannot be sRGB) while the scene is UNORM_SRGB. Resolving
		// sRGB-to-sRGB averages the samples in linear light, which is correct; the copy that follows
		// moves the bytes unchanged (both formats belong to the R8G8B8A8 family).
		ID3D12Resource* source = m_SceneColor.Get();
		if (kMsaaSamples > 1)
		{
			const D3D12_RESOURCE_BARRIER before[] = {
				gpu::TransitionBarrier(m_SceneColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE),
				gpu::TransitionBarrier(m_SceneResolved.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST),
			};
			commandList->ResourceBarrier((UINT)std::size(before), before);
			commandList->ResolveSubresource(m_SceneResolved.Get(), 0, m_SceneColor.Get(), 0, kSceneFormat);

			const D3D12_RESOURCE_BARRIER after[] = {
				gpu::TransitionBarrier(m_SceneColor.Get(), D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET),
				gpu::TransitionBarrier(m_SceneResolved.Get(), D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE),
				gpu::TransitionBarrier(GetBackBuffer(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST),
			};
			commandList->ResourceBarrier((UINT)std::size(after), after);
			source = m_SceneResolved.Get();
		}
		else
		{
			const D3D12_RESOURCE_BARRIER before[] = {
				gpu::TransitionBarrier(m_SceneColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE),
				gpu::TransitionBarrier(GetBackBuffer(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST),
			};
			commandList->ResourceBarrier((UINT)std::size(before), before);
		}

		commandList->CopyResource(GetBackBuffer(), source);

		D3D12_RESOURCE_BARRIER finish[2] = {
			gpu::TransitionBarrier(GetBackBuffer(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET),
			gpu::TransitionBarrier(m_SceneColor.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET),
		};
		commandList->ResourceBarrier(kMsaaSamples > 1 ? 1u : 2u, finish);
	}

	void GpuDevice::ReleaseSwapChainResources()
	{
		for (ComPtr<ID3D12Resource>& backBuffer : m_BackBuffers)
		{
			backBuffer.Reset();
		}
		m_DepthBuffer.Reset();
		m_SceneColor.Reset();
		m_SceneResolved.Reset();
	}

	void GpuDevice::Resize(UINT width, UINT height)
	{
		if (width == 0 || height == 0 || (width == m_Width && height == m_Height))
		{
			return;
		}

		// The swap chain images may still be in use by the GPU; all references must be gone before resizing.
		WaitForIdle();
		ReleaseSwapChainResources();

		m_Width = width;
		m_Height = height;
		GE_CHECK_HR(m_SwapChain->ResizeBuffers(kBackBufferCount, width, height, kBackBufferFormat,
			m_TearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0));
		CreateSwapChainResources();
	}

	ID3D12GraphicsCommandList6* GpuDevice::BeginFrame()
	{
		FrameContext& frame = m_Frames[m_FrameIndex];

		// The GPU may still be working on the frame that used this slot kFramesInFlight frames ago.
		WaitForFenceValue(frame.FenceValue);

		// Safe now: nothing on the GPU reads this allocator's memory or this upload region any more.
		GE_CHECK_HR(frame.Allocator->Reset());
		GE_CHECK_HR(m_CommandList->Reset(frame.Allocator.Get(), nullptr));
		m_Upload.BeginFrame(m_FrameIndex);

		const D3D12_RESOURCE_BARRIER toRenderTarget = gpu::TransitionBarrier(GetBackBuffer(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_CommandList->ResourceBarrier(1, &toRenderTarget);

		ID3D12DescriptorHeap* heaps[] = { m_ShaderHeap.GetHeap() };
		m_CommandList->SetDescriptorHeaps(1, heaps);

		return m_CommandList.Get();
	}

	void GpuDevice::EndFrame(bool vsync)
	{
		const D3D12_RESOURCE_BARRIER toPresent = gpu::TransitionBarrier(GetBackBuffer(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
		m_CommandList->ResourceBarrier(1, &toPresent);
		GE_CHECK_HR(m_CommandList->Close());

		ID3D12CommandList* lists[] = { m_CommandList.Get() };
		m_Queue->ExecuteCommandLists(1, lists);

		// Sync interval 1 waits for the monitor's refresh. 0 with tearing allowed runs as fast as possible,
		// which is what you want when measuring performance.
		const UINT syncInterval = vsync ? 1 : 0;
		const UINT presentFlags = (!vsync && m_TearingSupported) ? DXGI_PRESENT_ALLOW_TEARING : 0;
		GE_CHECK_HR(m_SwapChain->Present(syncInterval, presentFlags));

		// Mark the end of this frame on the GPU timeline.
		++m_LastSignaledValue;
		GE_CHECK_HR(m_Queue->Signal(m_Fence.Get(), m_LastSignaledValue));
		m_Frames[m_FrameIndex].FenceValue = m_LastSignaledValue;

		m_FrameIndex = (m_FrameIndex + 1) % kFramesInFlight;
		m_BackBufferIndex = m_SwapChain->GetCurrentBackBufferIndex();
	}

	void GpuDevice::WaitForFenceValue(UINT64 value)
	{
		if (m_Fence->GetCompletedValue() < value)
		{
			// Ask the fence to set the event when it reaches the value, and sleep until then.
			GE_CHECK_HR(m_Fence->SetEventOnCompletion(value, m_FenceEvent));
			WaitForSingleObject(m_FenceEvent, INFINITE);
		}
	}

	void GpuDevice::WaitForIdle()
	{
		if (!m_Queue || !m_Fence)
		{
			return;
		}
		++m_LastSignaledValue;
		GE_CHECK_HR(m_Queue->Signal(m_Fence.Get(), m_LastSignaledValue));
		WaitForFenceValue(m_LastSignaledValue);
	}

	ComPtr<ID3D12Resource> GpuDevice::CreateBuffer(UINT64 sizeInBytes, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES initialState, const wchar_t* debugName)
	{
		ComPtr<ID3D12Resource> buffer;
		const D3D12_HEAP_PROPERTIES heap = gpu::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
		const D3D12_RESOURCE_DESC desc = gpu::BufferDesc(sizeInBytes, flags);
		GE_CHECK_HR(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, initialState, nullptr, IID_PPV_ARGS(&buffer)));
		buffer->SetName(debugName);
		return buffer;
	}

	void GpuDevice::UploadBuffer(ID3D12Resource* destination, const void* data, UINT64 sizeInBytes, D3D12_RESOURCE_STATES finalState)
	{
		// 1. A temporary buffer in upload memory that the CPU can write.
		ComPtr<ID3D12Resource> staging;
		const D3D12_HEAP_PROPERTIES heap = gpu::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const D3D12_RESOURCE_DESC desc = gpu::BufferDesc(sizeInBytes);
		GE_CHECK_HR(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)));

		void* mapped = nullptr;
		const D3D12_RANGE noRead = { 0, 0 };
		GE_CHECK_HR(staging->Map(0, &noRead, &mapped));
		std::memcpy(mapped, data, (size_t)sizeInBytes);
		staging->Unmap(0, nullptr);

		// 2. A one-off command list that copies it into the destination.
		ComPtr<ID3D12CommandAllocator> allocator;
		ComPtr<ID3D12GraphicsCommandList> list;
		GE_CHECK_HR(m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
		GE_CHECK_HR(m_Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));

		// Buffers created in COMMON are promoted to COPY_DEST automatically on first use (implicit
		// state promotion), so no barrier is needed before the copy.
		list->CopyBufferRegion(destination, 0, staging.Get(), 0, sizeInBytes);
		if (finalState != D3D12_RESOURCE_STATE_COPY_DEST && finalState != D3D12_RESOURCE_STATE_COMMON)
		{
			const D3D12_RESOURCE_BARRIER barrier = gpu::TransitionBarrier(destination, D3D12_RESOURCE_STATE_COPY_DEST, finalState);
			list->ResourceBarrier(1, &barrier);
		}
		GE_CHECK_HR(list->Close());

		ID3D12CommandList* lists[] = { list.Get() };
		m_Queue->ExecuteCommandLists(1, lists);

		// 3. Wait, so the staging buffer can be released when this function returns.
		WaitForIdle();
	}
}
