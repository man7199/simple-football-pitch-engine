#pragma once

#include <DirectXMath.h>

namespace ge
{
	class Window;

	/**
	 * Free-flying camera.
	 *
	 * Controls: hold the right mouse button to look around; W/S forward/back, A/D left/right,
	 * E/Q up/down; Shift = 4x faster, Ctrl = 4x slower (for grass close-ups).
	 *
	 * Space: centimetres, X forward, Y right, Z up (left-handed, the same as Unreal).
	 * Yaw 0 looks along +X, yaw 90 degrees along +Y. Pitch is positive looking up.
	 *
	 * The projection uses reversed Z: depth 1 at the near plane, 0 at the far plane. That is simply
	 * XMMatrixPerspectiveFovLH with near and far swapped.
	 */
	class Camera
	{
	public:
		/**
		 * allowMouse: false while the mouse is over the UI, so a right click there does not start looking
		 * (looking that has started continues until the button is released).
		 * allowKeyboard: false while a UI text box is being typed into.
		 */
		void Update(Window& window, float deltaSeconds, bool allowMouse = true, bool allowKeyboard = true);

		/** True while the right mouse button turns the camera. */
		bool IsLooking() const { return m_Looking; }

		float GetYaw() const { return m_Yaw; }
		float GetPitch() const { return m_Pitch; }

		void SetPosition(const DirectX::XMFLOAT3& position) { m_Position = position; }
		void SetRotation(float yawRadians, float pitchRadians) { m_Yaw = yawRadians; m_Pitch = pitchRadians; }
		void SetAspectRatio(float aspect) { m_Aspect = aspect; }

		const DirectX::XMFLOAT3& GetPosition() const { return m_Position; }
		DirectX::XMVECTOR GetForward() const;
		DirectX::XMVECTOR GetRight() const;

		DirectX::XMMATRIX GetView() const;
		DirectX::XMMATRIX GetProjection() const;
		DirectX::XMMATRIX GetViewProjection() const { return DirectX::XMMatrixMultiply(GetView(), GetProjection()); }

		float GetVerticalFov() const { return m_FovY; }
		float GetAspectRatio() const { return m_Aspect; }
		float GetNearZ() const { return m_NearZ; }
		float GetFarZ() const { return m_FarZ; }
		void SetVerticalFov(float radians) { m_FovY = radians; }

	private:
		DirectX::XMFLOAT3 m_Position = { 0.f, -3700.f, 170.f };
		float m_Yaw = DirectX::XM_PIDIV2;	// looking along +Y: from the touchline into the pitch
		float m_Pitch = -0.25f;

		float m_FovY = DirectX::XMConvertToRadians(60.f);
		float m_Aspect = 16.f / 9.f;
		float m_NearZ = 5.f;				// cm; small so blades right in front of the camera are not clipped
		float m_FarZ = 300000.f;

		bool m_Looking = false;

		float m_MoveSpeed = 600.f;			// cm/s
		float m_LookSensitivity = 0.0025f;	// radians per mouse count
	};
}
