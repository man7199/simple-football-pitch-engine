#include "core/Input.h"

#include "core/Window.h"

namespace ge::Input
{
	namespace
	{
		GameInput g_Input;
	}

	const GameInput& Get()
	{
		return g_Input;
	}

	void CaptureFrom(const Window& window, bool enabled)
	{
		g_Input.Enabled = enabled;
		for (int key = 0; key < 256; ++key)
		{
			g_Input.KeyDown[key] = window.IsKeyDown(key);
			g_Input.KeyPressed[key] = window.WasKeyPressed(key);
		}
		for (int button = 0; button < 3; ++button)
		{
			g_Input.MouseDown[button] = window.IsMouseButtonDown(button);
			g_Input.MousePressed[button] = window.WasMouseButtonPressed(button);
		}
		g_Input.MouseDeltaX = window.GetMouseDeltaX();
		g_Input.MouseDeltaY = window.GetMouseDeltaY();
	}

	void Set(const GameInput& input)
	{
		g_Input = input;
	}
}
