#include "render/Camera.h"

#include "core/Window.h"

#include <algorithm>

using namespace DirectX;

namespace ge
{
	XMVECTOR Camera::GetForward() const
	{
		const float cosPitch = cosf(m_Pitch);
		return XMVectorSet(cosPitch * cosf(m_Yaw), cosPitch * sinf(m_Yaw), sinf(m_Pitch), 0.f);
	}

	XMVECTOR Camera::GetRight() const
	{
		// Forward turned by +90 degrees, flat on the ground. This is the same vector XMMatrixLookToLH
		// uses as the view's X axis (cross(up, forward)) when the camera is level.
		return XMVectorSet(-sinf(m_Yaw), cosf(m_Yaw), 0.f, 0.f);
	}

	void Camera::Update(Window& window, float deltaSeconds, bool allowMouse, bool allowKeyboard)
	{
		// ---- Look: only while the right mouse button is held, so the cursor is free otherwise ----
		if (!m_Looking && allowMouse && window.WasMouseButtonPressed(1))
		{
			m_Looking = true;
		}
		if (m_Looking && !window.IsMouseButtonDown(1))
		{
			m_Looking = false;
		}
		window.SetMouseCaptured(m_Looking);
		if (m_Looking)
		{
			m_Yaw += window.GetMouseDeltaX() * m_LookSensitivity;
			m_Pitch -= window.GetMouseDeltaY() * m_LookSensitivity;
			// Not quite straight up or down: there the view matrix would have no sensible "up".
			const float limit = XMConvertToRadians(89.f);
			m_Pitch = std::clamp(m_Pitch, -limit, limit);
		}

		// ---- Move ----
		if (!allowKeyboard)
		{
			return;
		}
		float speed = m_MoveSpeed;
		if (window.IsKeyDown(VK_SHIFT))
		{
			speed *= 4.f;
		}
		if (window.IsKeyDown(VK_CONTROL))
		{
			speed *= 0.25f;
		}

		const float forwardInput = (window.IsKeyDown('W') ? 1.f : 0.f) - (window.IsKeyDown('S') ? 1.f : 0.f);
		const float rightInput = (window.IsKeyDown('D') ? 1.f : 0.f) - (window.IsKeyDown('A') ? 1.f : 0.f);
		const float upInput = (window.IsKeyDown('E') ? 1.f : 0.f) - (window.IsKeyDown('Q') ? 1.f : 0.f);

		XMVECTOR move = XMVectorScale(GetForward(), forwardInput);
		move = XMVectorAdd(move, XMVectorScale(GetRight(), rightInput));
		move = XMVectorAdd(move, XMVectorSet(0.f, 0.f, upInput, 0.f));

		XMVECTOR position = XMLoadFloat3(&m_Position);
		position = XMVectorAdd(position, XMVectorScale(move, speed * deltaSeconds));
		XMStoreFloat3(&m_Position, position);

		// Never below the pitch.
		m_Position.z = std::max(m_Position.z, 2.f);
	}

	XMMATRIX Camera::GetView() const
	{
		const XMVECTOR eye = XMLoadFloat3(&m_Position);
		return XMMatrixLookToLH(eye, GetForward(), XMVectorSet(0.f, 0.f, 1.f, 0.f));
	}

	XMMATRIX Camera::GetProjection() const
	{
		// Reversed Z: far and near swapped. Depth is 1 at m_NearZ and 0 at m_FarZ.
		return XMMatrixPerspectiveFovLH(m_FovY, m_Aspect, m_FarZ, m_NearZ);
	}
}
