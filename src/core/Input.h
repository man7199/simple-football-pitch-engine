#pragma once

namespace ge
{
	class Window;

	/**
	 * The keyboard and mouse as the game sees them this frame.
	 *
	 * Components have no window of their own, so the App copies the window's input here once per
	 * frame, before Scene::Update, and game code reads it with Input::Get(). The copy is switched off
	 * (Enabled false: nothing is down, nothing moves) whenever the game must not react: in the editor,
	 * while a menu is open, while the game is paused, or when the window does not have the focus. So
	 * the player never walks off because W was pressed in a text box.
	 *
	 *   const GameInput& input = Input::Get();
	 *   if (input.IsKeyDown('W')) ...
	 *   yaw += input.GetMouseDeltaX() * sensitivity;
	 */
	struct GameInput
	{
		bool Enabled = false;

		bool KeyDown[256] = {};
		bool KeyPressed[256] = {};
		bool MouseDown[3] = {};
		bool MousePressed[3] = {};
		float MouseDeltaX = 0.f;	// mouse counts, as Window reports them
		float MouseDeltaY = 0.f;

		/** Virtual key codes: 'W', VK_SPACE, ... */
		bool IsKeyDown(int virtualKey) const { return Enabled && virtualKey >= 0 && virtualKey < 256 && KeyDown[virtualKey]; }
		bool WasKeyPressed(int virtualKey) const { return Enabled && virtualKey >= 0 && virtualKey < 256 && KeyPressed[virtualKey]; }
		/** 0 = left, 1 = right, 2 = middle. */
		bool IsMouseButtonDown(int button) const { return Enabled && button >= 0 && button < 3 && MouseDown[button]; }
		bool WasMouseButtonPressed(int button) const { return Enabled && button >= 0 && button < 3 && MousePressed[button]; }
		float GetMouseDeltaX() const { return Enabled ? MouseDeltaX : 0.f; }
		float GetMouseDeltaY() const { return Enabled ? MouseDeltaY : 0.f; }
	};

	namespace Input
	{
		/** This frame's input for game code. */
		const GameInput& Get();

		/** Copies the window's input (App, once per frame). enabled: whether the game may use it now. */
		void CaptureFrom(const Window& window, bool enabled);

		/** Sets the input directly (tests). */
		void Set(const GameInput& input);
	}
}
