#pragma once

#include <Windows.h>

namespace ge
{
	/**
	 * A Win32 window plus the keyboard and mouse state the game needs.
	 *
	 * Windows talks to a program through messages (key pressed, window resized, ...). ProcessMessages()
	 * handles everything that arrived since the last frame and updates the input state, so the rest of
	 * the frame can simply ask "is W down?".
	 *
	 * Mouse movement for the camera comes from Raw Input, not from the cursor position: raw input
	 * reports how far the mouse moved even when the cursor is stuck at the edge of the screen.
	 */
	class Window
	{
	public:
		bool Create(const wchar_t* title, int width, int height);
		void Destroy();

		/** Handles all pending window messages. Returns false once the window has been closed. */
		bool ProcessMessages();

		/** Call at the very end of a frame: clears "pressed this frame" and the mouse movement. */
		void EndFrame();

		void SetTitle(const wchar_t* title);
		/** Fills the screen (still a window, with its title bar): how an exported game starts. */
		void Maximize();
		/**
		 * Full screen without a border, on the monitor the window is on (still a window underneath:
		 * Alt+Tab and other monitors stay as they are). Off puts the window back where and as it was.
		 */
		void SetFullScreen(bool fullScreen);
		bool IsFullScreen() const { return m_FullScreen; }

		/**
		 * A function that sees every window message first (the UI library uses it for its input). If it
		 * returns true the message counts as handled and the window does nothing else with it.
		 */
		using MessageHook = bool (*)(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
		void SetMessageHook(MessageHook hook) { m_MessageHook = hook; }

		HWND GetHandle() const { return m_Handle; }
		int GetWidth() const { return m_Width; }
		int GetHeight() const { return m_Height; }
		bool IsMinimized() const { return m_Minimized; }

		/** True once after the size of the window has changed. */
		bool ConsumeResize()
		{
			const bool resized = m_Resized;
			m_Resized = false;
			return resized;
		}

		// ---- Input ----

		/** Virtual key codes: 'W', 'A', VK_SPACE, VK_ESCAPE, VK_SHIFT, ... */
		bool IsKeyDown(int virtualKey) const { return virtualKey >= 0 && virtualKey < 256 && m_KeyDown[virtualKey]; }
		bool WasKeyPressed(int virtualKey) const { return virtualKey >= 0 && virtualKey < 256 && m_KeyPressed[virtualKey]; }

		/** 0 = left, 1 = right, 2 = middle. */
		bool IsMouseButtonDown(int button) const { return button >= 0 && button < 3 && m_MouseDown[button]; }
		bool WasMouseButtonPressed(int button) const { return button >= 0 && button < 3 && m_MousePressed[button]; }

		/** How far the mouse moved this frame, in mouse counts (not pixels). */
		float GetMouseDeltaX() const { return m_MouseDeltaX; }
		float GetMouseDeltaY() const { return m_MouseDeltaY; }

		/** Hides the cursor and keeps it inside the window, for mouse look. */
		void SetMouseCaptured(bool captured);
		bool IsMouseCaptured() const { return m_MouseCaptured; }

	private:
		static LRESULT CALLBACK StaticWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
		LRESULT HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
		void ClearInput();

		HWND m_Handle = nullptr;
		int m_Width = 0;
		int m_Height = 0;
		bool m_Minimized = false;
		bool m_Resized = false;
		bool m_Closed = false;
		bool m_FullScreen = false;
		WINDOWPLACEMENT m_WindowedPlacement = { sizeof(WINDOWPLACEMENT) };	// where it was before full screen
		LONG m_WindowedStyle = 0;

		bool m_KeyDown[256] = {};
		bool m_KeyPressed[256] = {};
		bool m_MouseDown[3] = {};
		bool m_MousePressed[3] = {};
		float m_MouseDeltaX = 0.f;
		float m_MouseDeltaY = 0.f;
		bool m_MouseCaptured = false;

		MessageHook m_MessageHook = nullptr;
	};
}
