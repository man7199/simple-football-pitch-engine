#pragma once

#include "gpu/D3D12Helpers.h"

#include <Windows.h>
#include <vector>

struct ImFont;
struct ImGui_ImplDX12_InitInfo;

namespace ge
{
	class DescriptorHeap;
	class GpuDevice;
	class Window;

	/**
	 * Dear ImGui (external/imgui) set up for this engine: the Win32 backend for input, the DirectX 12
	 * backend for drawing.
	 *
	 * ImGui is an "immediate mode" UI: there are no widget objects. Every frame the code simply calls
	 * ImGui::Button("Delete") where the button should be, and the call returns true on the frame it is
	 * clicked. ImGui remembers the little state it needs (window positions, which box is being edited)
	 * by the widgets' labels. That makes tools very quick to write, which is why most engines use it.
	 *
	 * Per frame:  BeginFrame()  ->  any ImGui:: calls (the Editor)  ->  Render(commandList)
	 *
	 * Two details specific to this engine:
	 *  - The back buffer's normal view is sRGB, but ImGui's colours are already sRGB values. Drawing
	 *    them through the sRGB view would apply the gamma curve twice and wash the UI out, so the UI is
	 *    drawn through a second, plain UNORM view of the same back buffer (GpuDevice::GetBackBufferUiRtv).
	 *  - The DX12 backend asks the application for descriptor slots for its textures (the font atlas,
	 *    which can grow while running). They come from a small block of the engine's shader heap with a
	 *    free list, because the heap itself never gives slots back.
	 */
	class ImGuiLayer
	{
	public:
		bool Initialize(Window& window, GpuDevice& device);
		void Shutdown();

		/** Starts a new UI frame. Call once per frame before any ImGui:: call. */
		void BeginFrame();

		/** Finishes the UI frame and draws it on top of the back buffer. */
		void Render(ID3D12GraphicsCommandList* commandList, GpuDevice& device);

		/** True while the mouse is over a UI window: the 3D view must not react to clicks then. */
		bool WantsMouse() const;
		/** True while a text box has keyboard focus: no camera movement or hotkeys then. */
		bool WantsKeyboard() const;

		/** Turns ImGui's mouse handling off while the camera captures the mouse for looking around. */
		void SetMouseEnabled(bool enabled);

		/**
		 * The game HUD's font: bold Segoe UI from Windows' fonts (the UE HUD's first choice), or Arial,
		 * or null if neither is there. The editor keeps ImGui's own font.
		 */
		ImFont* GetHudFont() const { return m_HudFont; }

		/** Feeds a window message to ImGui. Installed with Window::SetMessageHook. */
		static bool HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

	private:
		static void AllocateDescriptor(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu);
		static void FreeDescriptor(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu);

		static constexpr UINT kDescriptorCount = 16;

		ImFont* m_HudFont = nullptr;
		DescriptorHeap* m_Heap = nullptr;
		UINT m_FirstDescriptor = 0;
		std::vector<UINT> m_FreeDescriptors;
		bool m_Initialized = false;
	};
}
