#pragma once

#include <DirectXMath.h>

#include <cmath>

namespace ge
{
	/**
	 * What the game tells the lighting each frame (GameModule::PrepareLighting). The engine knows nothing
	 * about runs; it only hears that the player is heading somewhere, and SkySettings decides what to do
	 * with that.
	 */
	struct LightingInputs
	{
		bool HasHeading = false;		// the game has a direction the player is going (ENDLESS: the run)
		float HeadingDegrees = 0.f;		// compass direction: 0 = +X, 90 = +Y
	};

	/**
	 * The sun and the sky: where the sun is and how the sky looks. Part of RenderOptions, edited in the
	 * "Grass and rendering" panel (Sun and sky) and saved with the editor settings.
	 *
	 * Everything lit by the sun (ground, grass, objects) and the sky's sun disc use the one direction the
	 * frame gets from GetSunDirection, so the disc is always where the light comes from.
	 */
	struct SkySettings
	{
		// ---- The sun when nothing moves it (the editor, the menu, the levels) ----
		float SunElevation = 35.f;			// degrees above the horizon
		float SunAzimuth = 215.f;			// compass direction towards the sun: 0 = +X, 90 = +Y

		// ---- The sun ahead of the player's heading (ENDLESS: you run from the dead zone towards it) ----
		// The far grass ahead is then always backlit (the far grass's sheen). Turned a little to the side,
		// so the players you pass to are lit from the side rather than seen against the light.
		bool SunAhead = true;
		float SunAheadSide = 35.f;			// degrees from the heading (to the left; negative: right)
		float SunAheadElevation = 20.f;		// degrees: low enough to be in view while running

		// ---- Sky look (linear radiance before tone mapping) ----
		float ZenithColor[3] = { 0.10f, 0.24f, 0.62f };
		float HorizonColor[3] = { 0.40f, 0.53f, 0.78f };
		float SunDiscRadius = 0.6f;			// degrees (the real sun: 0.27; bigger to read on screen)
		float SunDiscBrightness = 15.f;		// x the sun's colour: far past white after tone mapping

		/** Unit vector from the ground towards the sun this frame. */
		DirectX::XMFLOAT3 GetSunDirection(const LightingInputs& inputs) const
		{
			const bool ahead = SunAhead && inputs.HasHeading;
			const float elevation = DirectX::XMConvertToRadians(ahead ? SunAheadElevation : SunElevation);
			const float azimuth = DirectX::XMConvertToRadians(ahead ? inputs.HeadingDegrees + SunAheadSide : SunAzimuth);
			return { std::cos(elevation) * std::cos(azimuth), std::cos(elevation) * std::sin(azimuth), std::sin(elevation) };
		}
	};
}
