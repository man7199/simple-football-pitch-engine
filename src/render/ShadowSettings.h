#pragma once

#include <algorithm>
#include <cstdint>

namespace ge
{
	/**
	 * The sun's shadows: what casts them and how the shadow map is laid out. Part of RenderOptions,
	 * edited in the "Grass and rendering" panel (Shadows) and saved with the editor settings.
	 *
	 * Every caster is drawn once per cascade it reaches; the receivers (ground, grass, objects) look the
	 * shadow up in their pixel shaders (shaders/Shadows.hlsli).
	 */
	struct ShadowSettings
	{
		bool Enabled = true;

		// ---- What casts (MeshRenderer::Shadow decides which group an object is in) ----
		bool ObjectsCast = true;		// players, bots, the ball
		bool SceneryCast = true;		// the stands
		bool GrassCasts = true;			// the near blades, into the first GrassCascades cascades
		int GrassCascades = 1;			// grass is tiny: beyond the first cascade its shadow is under a texel
		/**
		 * cm from the camera: the grass's shadows on the grass and the ground fade out by here, before
		 * the near blades and the first cascade end (see GetGrassShadowBias in GrassAverage.hlsli).
		 */
		float GrassShadowFade = 800.f;

		// ---- The shadow map ----
		int CascadeCount = 4;			// 1..4
		int Resolution = 2048;			// texels per side of each cascade: 1024, 2048 or 4096
		float Distance = 20000.f;		// cm from the camera; no shadows beyond
		float FadeFraction = 0.15f;		// the last part of Distance over which they fade out
		/**
		 * Where the cascades split the view: 0 = even slices (the near one wastes texels far away), 1 =
		 * logarithmic (each slice a fixed factor longer: the same texels per pixel everywhere, but a tiny
		 * first slice). In between is the usual choice ("practical split scheme").
		 */
		float SplitBlend = 0.8f;

		// ---- The look ----
		float Softness = 1.5f;			// filter spacing in texels: softer, wider shadow edges
		float NormalBias = 1.5f;		// texels: more removes self-shadowing stripes (acne), too much lifts shadows off the ground

		void Validate()
		{
			CascadeCount = std::clamp(CascadeCount, 1, 4);
			Resolution = Resolution <= 1024 ? 1024 : (Resolution <= 2048 ? 2048 : 4096);
			GrassCascades = std::clamp(GrassCascades, 1, 4);
			GrassShadowFade = std::clamp(GrassShadowFade, 100.f, 10000.f);
			Distance = std::clamp(Distance, 1000.f, 150000.f);
			FadeFraction = std::clamp(FadeFraction, 0.f, 0.5f);
			SplitBlend = std::clamp(SplitBlend, 0.f, 1.f);
			Softness = std::clamp(Softness, 0.f, 4.f);
			NormalBias = std::clamp(NormalBias, 0.f, 8.f);
		}
	};
}
