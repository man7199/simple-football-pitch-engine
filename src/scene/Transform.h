#pragma once

#include <DirectXMath.h>

namespace ge
{
	/**
	 * Where a game object is: position, rotation and scale.
	 *
	 * Rotation is kept as yaw / pitch / roll in degrees, because that is what a person types into the
	 * inspector. Yaw turns around +Z (up): 0 faces +X, 90 faces +Y, the same as the camera. Pitch
	 * tilts the nose up, roll turns around the facing direction.
	 *
	 * The world matrix is scale, then Spin, then roll, pitch, yaw, then the position (row vectors, so
	 * the matrices multiply left to right in that order).
	 *
	 * Spin is a quaternion for things that turn freely while the game runs: the ball rolling over the
	 * grass. Accumulating yaw / pitch / roll angles for that would end in gimbal lock. It is not shown
	 * in the inspector and not saved (play mode puts the scene back on Stop anyway).
	 */
	struct Transform
	{
		DirectX::XMFLOAT3 Position = { 0.f, 0.f, 0.f };	// cm
		float Yaw = 0.f;									// degrees
		float Pitch = 0.f;
		float Roll = 0.f;
		DirectX::XMFLOAT3 Scale = { 1.f, 1.f, 1.f };
		DirectX::XMFLOAT4 Spin = { 0.f, 0.f, 0.f, 1.f };	// quaternion; identity = no spin

		DirectX::XMMATRIX GetRotationMatrix() const
		{
			using namespace DirectX;
			// DirectXMath turns clockwise looking down the axis (left-handed): RotationZ(+a) turns
			// +X towards +Y, which is what yaw wants. RotationY(+a) would turn +X downwards, so pitch
			// is negated to make positive pitch look up.
			return XMMatrixRotationX(XMConvertToRadians(Roll))
				* XMMatrixRotationY(XMConvertToRadians(-Pitch))
				* XMMatrixRotationZ(XMConvertToRadians(Yaw));
		}

		DirectX::XMMATRIX GetMatrix() const
		{
			using namespace DirectX;
			return XMMatrixScaling(Scale.x, Scale.y, Scale.z)
				* XMMatrixRotationQuaternion(XMLoadFloat4(&Spin))
				* GetRotationMatrix()
				* XMMatrixTranslation(Position.x, Position.y, Position.z);
		}

		/** The direction the object faces (its +X axis) in the world. */
		DirectX::XMVECTOR GetForward() const
		{
			using namespace DirectX;
			return XMVector3TransformNormal(XMVectorSet(1.f, 0.f, 0.f, 0.f), GetRotationMatrix());
		}
	};
}
