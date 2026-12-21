#include "core/Window.h"

#include "core/Log.h"

#include <windowsx.h>

namespace ge
{
	static const wchar_t* kWindowClassName = L"GrassEngineWindow";

	bool Window::Create(const wchar_t* title, int width, int height)
	{
		HINSTANCE instance = GetModuleHandleW(nullptr);

		WNDCLASSEXW windowClass = {};
		windowClass.cbSize = sizeof(windowClass);
		windowClass.style = CS_HREDRAW | CS_VREDRAW;
		windowClass.lpfnWndProc = &Window::StaticWindowProc;
		windowClass.hInstance = instance;
		windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		windowClass.lpszClassName = kWindowClassName;
		if (RegisterClassExW(&windowClass) == 0)
		{
			GE_LOG("RegisterClassExW failed (%lu)", GetLastError());
			return false;
		}

		// The size asked for is the drawable area; the window is bigger by its border and title bar.
		const DWORD style = WS_OVERLAPPEDWINDOW;
		RECT rect = { 0, 0, width, height };
		AdjustWindowRect(&rect, style, FALSE);

		// "this" is handed to CreateWindow so the static window procedure can find this object.
		m_Handle = CreateWindowExW(0, kWindowClassName, title, style, CW_USEDEFAULT, CW_USEDEFAULT,
			rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, this);
		if (m_Handle == nullptr)
		{
			GE_LOG("CreateWindowExW failed (%lu)", GetLastError());
			return false;
		}

		// Ask for raw mouse movement (usage page 1 = generic desktop, usage 2 = mouse).
		RAWINPUTDEVICE mouse = {};
		mouse.usUsagePage = 0x01;
		mouse.usUsage = 0x02;
		mouse.hwndTarget = m_Handle;
		RegisterRawInputDevices(&mouse, 1, sizeof(mouse));

		RECT client;
		GetClientRect(m_Handle, &client);
		m_Width = client.right - client.left;
		m_Height = client.bottom - client.top;

		ShowWindow(m_Handle, SW_SHOW);
		return true;
	}

	void Window::Destroy()
	{
		SetMouseCaptured(false);
		if (m_Handle != nullptr)
		{
			DestroyWindow(m_Handle);
			m_Handle = nullptr;
		}
		UnregisterClassW(kWindowClassName, GetModuleHandleW(nullptr));
	}

	bool Window::ProcessMessages()
	{
		MSG message;
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			if (message.message == WM_QUIT)
			{
				m_Closed = true;
			}
			TranslateMessage(&message);
			DispatchMessageW(&message);
		}
		return !m_Closed;
	}

	void Window::EndFrame()
	{
		for (bool& pressed : m_KeyPressed)
		{
			pressed = false;
		}
		for (bool& pressed : m_MousePressed)
		{
			pressed = false;
		}
		m_MouseDeltaX = 0.f;
		m_MouseDeltaY = 0.f;
	}

	void Window::Maximize()
	{
		ShowWindow(m_Handle, SW_MAXIMIZE);
	}

	void Window::SetFullScreen(bool fullScreen)
	{
		if (m_Handle == nullptr || fullScreen == m_FullScreen)
		{
			return;
		}
		if (fullScreen)
		{
			MONITORINFO monitor = { sizeof(MONITORINFO) };
			m_WindowedPlacement.length = sizeof(WINDOWPLACEMENT);
			if (!GetWindowPlacement(m_Handle, &m_WindowedPlacement) || !GetMonitorInfoW(MonitorFromWindow(m_Handle, MONITOR_DEFAULTTONEAREST), &monitor))
			{
				return;
			}
			m_WindowedStyle = GetWindowLongW(m_Handle, GWL_STYLE);
			SetWindowLongW(m_Handle, GWL_STYLE, m_WindowedStyle & ~WS_OVERLAPPEDWINDOW);
			const RECT& r = monitor.rcMonitor;
			SetWindowPos(m_Handle, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
		}
		else
		{
			SetWindowLongW(m_Handle, GWL_STYLE, m_WindowedStyle);
			SetWindowPlacement(m_Handle, &m_WindowedPlacement);
			SetWindowPos(m_Handle, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
		}
		m_FullScreen = fullScreen;
	}

	void Window::SetTitle(const wchar_t* title)
	{
		SetWindowTextW(m_Handle, title);
	}

	void Window::SetMouseCaptured(bool captured)
	{
		if (captured == m_MouseCaptured || m_Handle == nullptr)
		{
			return;
		}
		m_MouseCaptured = captured;

		if (captured)
		{
			// Keep the cursor inside the client area and hide it.
			RECT client;
			GetClientRect(m_Handle, &client);
			POINT topLeft = { client.left, client.top };
			POINT bottomRight = { client.right, client.bottom };
			ClientToScreen(m_Handle, &topLeft);
			ClientToScreen(m_Handle, &bottomRight);
			RECT clip = { topLeft.x, topLeft.y, bottomRight.x, bottomRight.y };
			ClipCursor(&clip);
			while (ShowCursor(FALSE) >= 0) {}
		}
		else
		{
			ClipCursor(nullptr);
			while (ShowCursor(TRUE) < 0) {}
		}
	}

	void Window::ClearInput()
	{
		for (int i = 0; i < 256; ++i)
		{
			m_KeyDown[i] = false;
			m_KeyPressed[i] = false;
		}
		for (int i = 0; i < 3; ++i)
		{
			m_MouseDown[i] = false;
			m_MousePressed[i] = false;
		}
	}

	LRESULT CALLBACK Window::StaticWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
	{
		// On the first message, remember which Window object this HWND belongs to.
		if (message == WM_NCCREATE)
		{
			const CREATESTRUCTW* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
		}

		Window* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if (window != nullptr)
		{
			return window->HandleMessage(hwnd, message, wParam, lParam);
		}
		return DefWindowProcW(hwnd, message, wParam, lParam);
	}

	LRESULT Window::HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
	{
		if (m_MessageHook != nullptr && m_MessageHook(hwnd, message, wParam, lParam))
		{
			return TRUE;
		}

		switch (message)
		{
		case WM_CLOSE:
			m_Closed = true;
			PostQuitMessage(0);
			return 0;

		case WM_SIZE:
		{
			const int width = LOWORD(lParam);
			const int height = HIWORD(lParam);
			m_Minimized = (wParam == SIZE_MINIMIZED) || width == 0 || height == 0;
			if (!m_Minimized && (width != m_Width || height != m_Height))
			{
				m_Width = width;
				m_Height = height;
				m_Resized = true;
			}
			return 0;
		}

		case WM_KILLFOCUS:
			// Keys released while another window has focus would otherwise stay "down" forever.
			ClearInput();
			SetMouseCaptured(false);
			return 0;

		case WM_KEYDOWN:
		case WM_SYSKEYDOWN:
			if (wParam < 256)
			{
				// Bit 30 is set when the key was already down: Windows' auto-repeat.
				const bool repeat = (lParam & (1 << 30)) != 0;
				if (!repeat)
				{
					m_KeyPressed[wParam] = true;
				}
				m_KeyDown[wParam] = true;
			}
			// Let Alt+F4 and friends through.
			if (message == WM_SYSKEYDOWN)
			{
				break;
			}
			return 0;

		case WM_KEYUP:
		case WM_SYSKEYUP:
			if (wParam < 256)
			{
				m_KeyDown[wParam] = false;
			}
			if (message == WM_SYSKEYUP)
			{
				break;
			}
			return 0;

		case WM_LBUTTONDOWN: m_MouseDown[0] = true; m_MousePressed[0] = true; return 0;
		case WM_LBUTTONUP:   m_MouseDown[0] = false; return 0;
		case WM_RBUTTONDOWN: m_MouseDown[1] = true; m_MousePressed[1] = true; return 0;
		case WM_RBUTTONUP:   m_MouseDown[1] = false; return 0;
		case WM_MBUTTONDOWN: m_MouseDown[2] = true; m_MousePressed[2] = true; return 0;
		case WM_MBUTTONUP:   m_MouseDown[2] = false; return 0;

		case WM_INPUT:
		{
			RAWINPUT raw = {};
			UINT size = sizeof(raw);
			if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1
				&& raw.header.dwType == RIM_TYPEMOUSE
				&& (raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0)
			{
				m_MouseDeltaX += (float)raw.data.mouse.lLastX;
				m_MouseDeltaY += (float)raw.data.mouse.lLastY;
			}
			break;
		}

		default:
			break;
		}

		// m_Handle is not set yet for the first few messages, which arrive inside CreateWindowExW.
		return DefWindowProcW(hwnd, message, wParam, lParam);
	}
}
