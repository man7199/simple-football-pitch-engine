// What grass looks like from far away, where a pixel sees many blades at once: their average colour and
// light. Shared by the blades (their prefiltered shading) and the ground (which shows that same average
// in the gaps between the far blades, and on past the last blade), so the two cannot drift apart.
//
// Needs Common.hlsli (Frame, GetAmbientLight) and a ConstantBuffer<GrassConstants> named Grass, declared
// before this file is included (GrassCommon.hlsli or Ground.hlsl). The caller looks the shadow up.

#ifndef GRASS_AVERAGE_HLSLI
#define GRASS_AVERAGE_HLSLI

/**
 * Where on a blade the average colour sits. A blade is dark at the root and bright at the tip; seen from
 * afar the eye (and a camera) averages that, and mostly sees the upper part, because the blades in front
 * hide the roots behind them.
 */
static const float kAverageBladeHeight = 0.65f;

/** A painted (white line) blade: dark grey at the root, white at the tip. */
static const float3 kPaintRootColor = float3(0.35f, 0.36f, 0.33f);
static const float3 kPaintTipColor = float3(0.75f, 0.75f, 0.72f);

/**
 * How much detail grass can show: from a blade's height on screen in pixels. Below about 2 pixels a pixel
 * lands on a random point of a random blade - a black root one pixel, a sunlit tip the next. That is the
 * speckle (aliasing): the shading changes faster than the pixels can sample it. The fix is to shade such
 * blades with their average instead (prefiltering), and keep the full detail close up.
 * 1 = full detail, 0 = the average only.
 */
float GetGrassDetail(float bladeHeight, float distanceToBlade)
{
	const float pixelsTall = bladeHeight * Frame.PixelsPerCm / max(distanceToBlade, 1.0f);
	return smoothstep(2.0f, 14.0f, pixelsTall);
}

/** The average albedo of a blade (root to tip) with the given brightness (1 = average; stripes move it). */
float3 GetAverageGrassAlbedo(float brightness)
{
	return lerp(Grass.RootColor, Grass.TipColor, kAverageBladeHeight) * brightness;
}

/**
 * Far sun lighting (Grass.FarSunLighting): how a whole field of grass, seen at a low angle, answers the sun.
 * It only depends on directions (to the camera, to the sun), which change slowly over the screen, so it
 * gives the far field large areas of light and shade with nothing small enough to shimmer.
 *   - sheen: looking towards the sun, light shines through the blades and glances off their waxy
 *     sides - the bright, slightly yellow glow of backlit grass
 *   - hotspot: with the sun behind you, you see only sunlit blades (every shadow hides behind its own
 *     blade), so the grass brightens around the point opposite the sun: the shadow of your head
 * Both grow as the view gets lower (grazing): from above, a field shows neither.
 */
float3 GetFarSunLight(float3 albedo, float3 toCamera, float3 toSun, float averageDiffuse)
{
	if (Grass.FarSunLighting == 0)
	{
		return float3(0.0f, 0.0f, 0.0f);
	}

	// 0 looking straight down, 1 along the ground. Far grass seen from eye height is near 1. Both fade out
	// as the sun sets (there is no direct light to shine through or to light the blades).
	const float grazing = pow(1.0f - saturate(toCamera.z), 4.0f) * saturate(toSun.z * 5.0f);

	const float towardsSun = saturate(dot(-toCamera, toSun));
	const float sheen = Grass.SheenStrength * pow(towardsSun, 3.0f) * grazing;

	const float awayFromSun = saturate(dot(toCamera, toSun));
	const float hotspot = Grass.HotspotStrength * pow(awayFromSun, 3.0f) * grazing;

	// The sheen is light through the blades (their colour) plus a little white from their surface; the
	// hotspot only brightens what the sun already lights (no shadows), so it scales the diffuse part.
	return Frame.SunColor * (sheen * (albedo * 2.0f + 0.02f) + hotspot * albedo * averageDiffuse);
}

/**
 * How far towards the sun (cm) a point in the grass looks before it starts counting shadows
 * (GetSunShadow's sunwardBias): far enough to leave out the grass around it, but only away from the camera.
 *
 * Close up, the blades shadow each other and the soil between them (the grass casts into the first
 * cascade). That detail cannot go on for ever: only the near blades cast, and only into the near
 * cascades. Cut off there, the grass would be darker up to that distance and lighter after it, with a
 * ring where it changes. So the grass's shadows on grass fade out smoothly before then
 * (FrameConstants::ShadowGrassFade) and the root darkening (the average self-shadow) carries on alone.
 * Players and stands are taller than the grass, so their shadows are not affected.
 */
float GetGrassShadowBias(float3 worldPosition)
{
	// The ray towards the sun leaves the grass after this far: the tallest blades are about 1.5 x the height.
	const float grassTop = Grass.BladeHeight * 1.5f;
	const float throughGrass = max(grassTop - worldPosition.z, 0.0f) / max(Frame.SunDirection.z, 0.2f);
	const float fade = saturate(distance(worldPosition, Frame.CameraPosition) / max(Frame.ShadowGrassFade, 1.0f));
	return throughGrass * fade * fade;
}

/**
 * Lighting averaged over many blades, both sides, root to tip:
 *   - they face every way, so their average normal is about straight up
 *   - half of their sides face away from the sun and let light through
 *   - the root shadow averages out to a constant
 *   - the specular highlight is broad and weak
 * sunShadow: 1 = in the sun, 0 = in shadow (GetSunShadow). It dims everything the sun gives (diffuse,
 * light through the blades, highlight, far sun lighting), not the sky.
 * Returns radiance (before tone mapping).
 */
float3 ShadeGrassAverage(float3 albedo, float3 worldPosition, float sunShadow)
{
	const float3 toCamera = normalize(Frame.CameraPosition - worldPosition);
	const float3 toSun = Frame.SunDirection;
	const float lookingIntoSun = pow(saturate(dot(-toCamera, toSun)), 4.0f);

	const float3 up = float3(0.0f, 0.0f, 1.0f);
	const float upDotSun = dot(up, toSun);
	const float averageDiffuse = saturate((upDotSun + 0.3f) / 1.3f);
	const float averageTransmission = Grass.Translucency * 0.25f * (0.35f + lookingIntoSun);
	const float averageOcclusion = 1.0f - Grass.RootDarkening * 0.3f;
	const float3 averageHalf = normalize(toSun + toCamera);
	const float averageSpecular = pow(saturate(dot(up, averageHalf)), Grass.Glossiness * 0.25f) * Grass.SpecularStrength * 0.5f * saturate(upDotSun);

	float3 radiance = albedo * Frame.SunColor * ((averageDiffuse + averageTransmission) * sunShadow);
	radiance += albedo * GetAmbientLight(up);
	radiance *= averageOcclusion;
	radiance += Frame.SunColor * (averageSpecular * averageOcclusion * sunShadow);
	radiance += GetFarSunLight(albedo, toCamera, toSun, averageDiffuse) * sunShadow;
	return radiance;
}

#endif // GRASS_AVERAGE_HLSLI
