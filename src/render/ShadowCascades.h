#pragma once

#include <DirectXMath.h>

namespace ge
{
	/**
	 * One cascade of the sun's shadow map: the box the sun's orthographic camera sees. In the cascade's
	 * view space it spans x and y in [-Radius, Radius] and z (the distance from the sun's side) in
	 * [0, Depth]; ViewProjection maps that to reversed-Z clip space (the sun's side is depth 1).
	 */
	struct ShadowCascade
	{
		DirectX::XMFLOAT4X4 View;
		DirectX::XMFLOAT4X4 ViewProjection;
		float Radius = 0.f;				// cm: half the side of the square the cascade covers
		float Depth = 0.f;				// cm: from the near plane (on the sun's side) to the far plane
		float TexelSize = 0.f;			// cm per texel
		float SliceNear = 0.f;			// cm along the camera's view: the slice of the view it covers
		float SliceFar = 0.f;

		/** True if a sphere (world centre, radius in cm) touches the box: then it may cast into this cascade. */
		bool Touches(const DirectX::XMFLOAT3& centre, float radius) const;
	};

	/** What fitting the cascades needs to know about the camera and the sun. */
	struct ShadowFitInput
	{
		DirectX::XMFLOAT4X4 CameraView;			// world -> camera (Camera::GetView)
		float VerticalFov = 1.f;				// radians
		float AspectRatio = 1.f;
		float NearZ = 5.f;						// cm
		float Distance = 20000.f;				// cm: the last cascade ends here
		DirectX::XMFLOAT3 SunDirection = { 0.f, 0.f, 1.f };	// unit vector towards the sun
		int CascadeCount = 4;
		int Resolution = 2048;					// texels per side
		float SplitBlend = 0.8f;				// 0 = even slices, 1 = logarithmic
		float CasterReach = 6000.f;				// cm behind each cascade (towards the sun) still drawn
	};

	/**
	 * Fits CascadeCount cascades (at most 4) to the camera's view:
	 *   1. The view is cut along its depth into slices (SplitBlend between even and logarithmic).
	 *   2. Each slice is enclosed in a sphere. A sphere looks the same from every direction, so the
	 *      cascade's size does not change when the camera turns: the texels stay the same size.
	 *   3. The sphere's centre is snapped to whole texels in the sun's view. As the camera moves, the
	 *      cascade then slides by whole texels and every caster lands on the same texels as before:
	 *      the edges of shadows do not crawl or shimmer.
	 *   4. The sun's camera is placed on the sun's side of the sphere, CasterReach further back, to catch
	 *      casters outside the sphere whose shadows fall into it (a stand next to the pitch).
	 * Pure maths (DirectXMath only), so it is tested without a GPU.
	 */
	void FitShadowCascades(const ShadowFitInput& input, ShadowCascade* cascades);
}
