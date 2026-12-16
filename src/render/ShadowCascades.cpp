#include "render/ShadowCascades.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge
{
	bool ShadowCascade::Touches(const XMFLOAT3& centre, float radius) const
	{
		const XMVECTOR inView = XMVector3TransformCoord(XMLoadFloat3(&centre), XMLoadFloat4x4(&View));
		const float x = XMVectorGetX(inView);
		const float y = XMVectorGetY(inView);
		const float z = XMVectorGetZ(inView);
		return std::fabs(x) <= Radius + radius && std::fabs(y) <= Radius + radius && z >= -radius && z <= Depth + radius;
	}

	void FitShadowCascades(const ShadowFitInput& input, ShadowCascade* cascades)
	{
		const int count = std::clamp(input.CascadeCount, 1, 4);
		const float resolution = (float)std::max(input.Resolution, 1);

		// ---- 1. Split the view along its depth ----
		const float nearZ = std::max(input.NearZ, 0.01f);
		const float farZ = std::max(input.Distance, nearZ * 2.f);
		float splits[5];
		splits[0] = nearZ;
		for (int i = 1; i <= count; ++i)
		{
			const float f = (float)i / (float)count;
			const float logarithmic = nearZ * std::pow(farZ / nearZ, f);
			const float even = nearZ + (farZ - nearZ) * f;
			splits[i] = even + (logarithmic - even) * input.SplitBlend;
		}

		// ---- The sun's orientation: the same for every cascade and every frame (while the sun stands still) ----
		const XMVECTOR toSun = XMVector3Normalize(XMLoadFloat3(&input.SunDirection));
		const XMVECTOR lookDirection = XMVectorNegate(toSun);
		// Any up that is not along the light works; a fixed one keeps the texel grid fixed in the world.
		const XMVECTOR up = std::fabs(XMVectorGetZ(toSun)) > 0.99f ? XMVectorSet(1.f, 0.f, 0.f, 0.f) : XMVectorSet(0.f, 0.f, 1.f, 0.f);
		const XMMATRIX sunRotation = XMMatrixLookToLH(XMVectorZero(), lookDirection, up);
		const XMMATRIX sunRotationInverse = XMMatrixInverse(nullptr, sunRotation);

		const XMMATRIX cameraToWorld = XMMatrixInverse(nullptr, XMLoadFloat4x4(&input.CameraView));
		const float tanHalfFovY = std::tan(0.5f * input.VerticalFov);
		const float tanHalfFovX = tanHalfFovY * input.AspectRatio;

		for (int i = 0; i < count; ++i)
		{
			// ---- 2. The slice's eight corners (camera space: +z forward), and a sphere round them ----
			XMVECTOR corners[8];
			int cornerCount = 0;
			const float depths[2] = { splits[i], splits[i + 1] };
			for (const float depth : depths)
			{
				const float halfWidth = depth * tanHalfFovX;
				const float halfHeight = depth * tanHalfFovY;
				for (int corner = 0; corner < 4; ++corner)
				{
					const float sx = (corner & 1) ? 1.f : -1.f;
					const float sy = (corner & 2) ? 1.f : -1.f;
					corners[cornerCount++] = XMVector3TransformCoord(XMVectorSet(sx * halfWidth, sy * halfHeight, depth, 1.f), cameraToWorld);
				}
			}
			XMVECTOR centre = XMVectorZero();
			for (const XMVECTOR& corner : corners)
			{
				centre = XMVectorAdd(centre, corner);
			}
			centre = XMVectorScale(centre, 1.f / 8.f);
			float radius = 0.f;
			for (const XMVECTOR& corner : corners)
			{
				radius = std::max(radius, XMVectorGetX(XMVector3Length(XMVectorSubtract(corner, centre))));
			}
			// Rounded up, so floating-point noise cannot change the size (and the texel size) from frame to frame.
			radius = std::ceil(radius / 16.f) * 16.f;
			const float texelSize = 2.f * radius / resolution;

			// ---- 3. Snap the centre to the texel grid of the sun's view ----
			XMVECTOR centreInSun = XMVector3TransformCoord(centre, sunRotation);
			centreInSun = XMVectorSetX(centreInSun, std::floor(XMVectorGetX(centreInSun) / texelSize) * texelSize);
			centreInSun = XMVectorSetY(centreInSun, std::floor(XMVectorGetY(centreInSun) / texelSize) * texelSize);
			centre = XMVector3TransformCoord(centreInSun, sunRotationInverse);

			// ---- 4. The sun's camera, behind the sphere on the sun's side ----
			const float back = radius + input.CasterReach;
			const XMVECTOR eye = XMVectorAdd(centre, XMVectorScale(toSun, back));
			const XMMATRIX view = XMMatrixLookToLH(eye, lookDirection, up);
			const float depth = back + radius;
			// Reversed Z: the near plane (at the eye) gets depth 1, the far plane 0.
			const XMMATRIX projection = XMMatrixOrthographicOffCenterLH(-radius, radius, -radius, radius, depth, 0.f);

			ShadowCascade& cascade = cascades[i];
			XMStoreFloat4x4(&cascade.View, view);
			XMStoreFloat4x4(&cascade.ViewProjection, XMMatrixMultiply(view, projection));
			cascade.Radius = radius;
			cascade.Depth = depth;
			cascade.TexelSize = texelSize;
			cascade.SliceNear = splits[i];
			cascade.SliceFar = splits[i + 1];
		}
	}
}
