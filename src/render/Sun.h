#pragma once

#include <DirectXMath.h>

#include <cmath>

namespace ge
{
	/**
	 * Where the sun is. The engine starts every frame with its default, a fixed afternoon sun; the game
	 * may move it (GameModule::PrepareLighting), e.g. to keep it ahead of a run. Everything lit by the sun
	 * (ground, grass, objects) and the sky's sun disc follow it, as they all read FrameConstants.SunDirection.
	 */
	struct SunSettings
	{
		float ElevationDegrees = 35.f;		// above the horizon
		float AzimuthDegrees = 215.f;		// compass direction towards the sun: 0 = +X, 90 = +Y

		/** Unit vector from the ground towards the sun. */
		DirectX::XMFLOAT3 GetDirection() const
		{
			const float elevation = DirectX::XMConvertToRadians(ElevationDegrees);
			const float azimuth = DirectX::XMConvertToRadians(AzimuthDegrees);
			return { std::cos(elevation) * std::cos(azimuth), std::cos(elevation) * std::sin(azimuth), std::sin(elevation) };
		}
	};
}
