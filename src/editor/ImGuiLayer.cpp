#include "editor/ImGuiLayer.h"

#include "core/Log.h"
#include "core/Window.h"
#include "gpu/DescriptorHeap.h"
#include "gpu/GpuDevice.h"

#include "imgui.h"
#include "imgui_impl_dx12.h"
#include "imgui_impl_win32.h"

#include <cstdio>
#include <cstring>

// Declared in imgui_impl_win32.h only inside "#if 0", so it does not pull <Windows.h> into every user.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace ge
{
	bool ImGuiLayer::Initialize(Window& window, GpuDevice& device)
	{
		IMGUI_CHECKVERSION();
		ImGui::CreateContext();

		ImGuiIO& io = ImGui::GetIO();
		// Window layout is saved next to the project (the working directory) between runs.
		io.IniFilename = "imgui.ini";

		ImGui::StyleColorsDark();
		ImGuiStyle& style = ImGui::GetStyle();
		style.WindowRounding = 4.f;
		style.FrameRounding = 3.f;
		style.GrabRounding = 3.f;
		style.Colors[ImGuiCol_WindowBg].w = 0.92f;	// a little see-through, so the grass shows behind

		// Fonts. The first one added is the default, so ImGui's own font goes first and stays the
		// editor's. The HUD's font is drawn at any size (ImGui 1.92 bakes sizes on demand), so one is enough.
		io.Fonts->AddFontDefault();
		m_HudFont = nullptr;
		char windowsDir[MAX_PATH] = {};
		if (GetWindowsDirectoryA(windowsDir, MAX_PATH) == 0)
		{
			strcpy_s(windowsDir, "C:\\Windows");
		}
		const char* const hudFontFiles[] = { "segoeuib.ttf", "seguisb.ttf", "segoeui.ttf", "arialbd.ttf", "arial.ttf" };
		for (const char* file : hudFontFiles)
		{
			char path[MAX_PATH];
			sprintf_s(path, "%s\\Fonts\\%s", windowsDir, file);
			// AddFontFromFileTTF asserts when the file is missing, so look first.
			if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
			{
				m_HudFont = io.Fonts->AddFontFromFileTTF(path, 20.f);
				if (m_HudFont != nullptr)
				{
					GE_LOG("HUD font: %s", path);
					break;
				}
			}
		}

		if (!ImGui_ImplWin32_Init(window.GetHandle()))
		{
			GE_LOG("ImGui: Win32 backend failed to start");
			return false;
		}

		// A block of slots in the shader-visible heap for ImGui's textures.
		m_Heap = &device.GetShaderHeap();
		m_FirstDescriptor = m_Heap->Allocate(kDescriptorCount).Index;
		m_FreeDescriptors.clear();
		for (UINT i = 0; i < kDescriptorCount; ++i)
		{
			m_FreeDescriptors.push_back(m_FirstDescriptor + kDescriptorCount - 1 - i);	// hand out the lowest first
		}

		ImGui_ImplDX12_InitInfo info;
		info.Device = device.GetDevice();
		info.CommandQueue = device.GetQueue();	// the backend uploads its font texture through this queue
		info.NumFramesInFlight = (int)GpuDevice::kFramesInFlight;
		info.RTVFormat = GpuDevice::kUiRtvFormat;
		info.DSVFormat = DXGI_FORMAT_UNKNOWN;	// the UI is drawn without depth
		info.UserData = this;
		info.SrvDescriptorHeap = m_Heap->GetHeap();
		info.SrvDescriptorAllocFn = &ImGuiLayer::AllocateDescriptor;
		info.SrvDescriptorFreeFn = &ImGuiLayer::FreeDescriptor;
		if (!ImGui_ImplDX12_Init(&info))
		{
			GE_LOG("ImGui: DirectX 12 backend failed to start");
			ImGui_ImplWin32_Shutdown();
			return false;
		}

		m_Initialized = true;
		GE_LOG("ImGui %s ready", IMGUI_VERSION);
		return true;
	}

	void ImGuiLayer::Shutdown()
	{
		if (!m_Initialized)
		{
			return;
		}
		ImGui_ImplDX12_Shutdown();
		ImGui_ImplWin32_Shutdown();
		ImGui::DestroyContext();
		m_Initialized = false;
	}

	void ImGuiLayer::BeginFrame()
	{
		ImGui_ImplDX12_NewFrame();
		ImGui_ImplWin32_NewFrame();
		ImGui::NewFrame();
	}

	void ImGuiLayer::Render(ID3D12GraphicsCommandList* commandList, GpuDevice& device)
	{
		ImGui::Render();

		const D3D12_CPU_DESCRIPTOR_HANDLE rtv = device.GetBackBufferUiRtv();
		commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
		// The backend sets its own root signature, pipeline, viewport and buffers, but uses whatever
		// descriptor heap is bound: the engine's shader heap, bound by GpuDevice::BeginFrame.
		ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), commandList);
	}

	bool ImGuiLayer::WantsMouse() const
	{
		return m_Initialized && ImGui::GetIO().WantCaptureMouse;
	}

	bool ImGuiLayer::WantsKeyboard() const
	{
		return m_Initialized && ImGui::GetIO().WantCaptureKeyboard;
	}

	void ImGuiLayer::SetMouseEnabled(bool enabled)
	{
		if (!m_Initialized)
		{
			return;
		}
		ImGuiIO& io = ImGui::GetIO();
		const ImGuiConfigFlags flags = ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;
		if (enabled)
		{
			io.ConfigFlags &= ~flags;
		}
		else
		{
			io.ConfigFlags |= flags;
		}
	}

	bool ImGuiLayer::HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
	{
		// Does nothing (returns 0) until ImGui has been created.
		return ImGui_ImplWin32_WndProcHandler(hwnd, message, wParam, lParam) != 0;
	}

	void ImGuiLayer::AllocateDescriptor(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu)
	{
		ImGuiLayer* self = static_cast<ImGuiLayer*>(info->UserData);
		GE_ASSERT(!self->m_FreeDescriptors.empty(), "ImGui needs more texture descriptors: raise ImGuiLayer::kDescriptorCount");
		const UINT index = self->m_FreeDescriptors.back();
		self->m_FreeDescriptors.pop_back();

		const DescriptorHandle handle = self->m_Heap->GetHandle(index);
		*outCpu = handle.Cpu;
		*outGpu = handle.Gpu;
	}

	void ImGuiLayer::FreeDescriptor(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE /*gpu*/)
	{
		ImGuiLayer* self = static_cast<ImGuiLayer*>(info->UserData);
		const SIZE_T start = self->m_Heap->GetHandle(0).Cpu.ptr;
		const UINT index = (UINT)((cpu.ptr - start) / self->m_Heap->GetDescriptorSize());
		self->m_FreeDescriptors.push_back(index);
	}
}
