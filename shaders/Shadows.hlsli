// Sun shadows: looking a point up in the cascaded shadow map (render/ShadowPass draws it).
//
// The shadow map is a picture of the scene taken from the sun, storing how far from the sun the nearest
// surface is at every texel. A point is in shadow when something nearer the sun covers it. One picture
// cannot be both sharp close up and reach far away, so there are up to four (cascades): each covers a
// slice of the camera's view, the nearest slice with the most texels per metre. A point uses the first
// cascade that contains it, and near a cascade's edge it blends into the next one so the change in
// sharpness has no visible line.
//
// Needs Common.hlsli (Frame). Pixel shaders only: the root signatures make t8 and s8 visible to the
// pixel shader (SHADOW_ROOT_PARAMETERS in RootSignatures.hlsli).
//
// Depth: the cascades use reversed Z like the camera (nearer the sun = larger), so a point is lit when
// its own depth is at least the stored one. The comparison sampler does that test per texel and
// filters the results: SampleCmp returns how much of the filtered area is lit, 0..1.

#ifndef SHADOWS_HLSLI
#define SHADOWS_HLSLI

Texture2DArray<float> ShadowMap : register(t8);			// one slice per cascade
SamplerComparisonState ShadowSampler : register(s8);	// GREATER_EQUAL, bilinear, clamp

/** Where a world point lands in a cascade: xy = texture coordinates, z = its depth from the sun. */
float3 GetShadowCoord(float3 worldPosition, uint cascade)
{
	// Orthographic: w is 1, no divide needed.
	const float4 clip = mul(float4(worldPosition, 1.0f), Frame.ShadowViewProjection[cascade]);
	return float3(clip.x * 0.5f + 0.5f, 0.5f - clip.y * 0.5f, clip.z);
}

/**
 * Percentage-closer filtering: nine bilinear comparisons in a 3 x 3 grid, ShadowSoftness texels apart.
 * Each comparison already blends 2 x 2 texels, so the edge is soft over about 4 texels and moves
 * smoothly when the sun or an object moves, instead of stepping a whole texel at a time.
 */
float SampleShadowCascade(float3 coord, uint cascade)
{
	const float spacing = Frame.ShadowSoftness * Frame.ShadowInvResolution;
	float lit = 0.0f;
	[unroll]
	for (int y = -1; y <= 1; ++y)
	{
		[unroll]
		for (int x = -1; x <= 1; ++x)
		{
			const float2 uv = coord.xy + float2((float)x, (float)y) * spacing;
			lit += ShadowMap.SampleCmpLevelZero(ShadowSampler, float3(uv, (float)cascade), coord.z);
		}
	}
	return lit * (1.0f / 9.0f);
}

/** The point moved along its normal by ShadowNormalBias texels of this cascade (see GetSunShadow). */
float3 GetShadowCoordWithBias(float3 worldPosition, float3 sunSideNormal, uint cascade)
{
	const float3 offset = sunSideNormal * (Frame.ShadowNormalBias * Frame.ShadowCascadeParams[cascade].x);
	return GetShadowCoord(worldPosition + offset, cascade);
}

/** How far inside the cascade's square the point is, in texture coordinates (0 at the edge). */
float GetCascadeInside(float3 coord)
{
	const float2 edge = min(coord.xy, 1.0f - coord.xy);
	return min(edge.x, edge.y);
}

/** The first cascade that holds the point, or ShadowCascadeCount if none does. */
uint FindShadowCascade(float3 worldPosition, float3 sunSideNormal, out float3 coord)
{
	// Keep the filter's taps inside the cascade.
	const float margin = (Frame.ShadowSoftness + 1.0f) * Frame.ShadowInvResolution;
	coord = float3(0.0f, 0.0f, 0.0f);
	[loop]
	for (uint cascade = 0; cascade < Frame.ShadowCascadeCount; ++cascade)
	{
		coord = GetShadowCoordWithBias(worldPosition, sunSideNormal, cascade);
		if (GetCascadeInside(coord) > margin && coord.z > 0.0f)
		{
			return cascade;
		}
	}
	return Frame.ShadowCascadeCount;
}

/**
 * How much sunlight reaches a point: 1 = lit, 0 = in shadow. Multiply the sun's part of the lighting by
 * it (not the sky's: shadows are lit by the sky).
 *
 * normal: the surface normal. The point is moved a little along it, towards the side the sun is on,
 * before the lookup. Without that a surface finds itself in the map (its own depth, give or take
 * rounding) and shadows itself in a pattern of stripes ("shadow acne"). The move is a number of texels,
 * so it grows with the cascade, like the rounding does.
 *
 * sunwardBias: cm to move the point straight towards the sun first. Along the sun's ray the point stays
 * on the same texel, so this only ignores whatever is closer than that to the point along the ray: the
 * grass uses it to leave out the blades around it (GetGrassShadowBias). 0 for everything else.
 */
float GetSunShadow(float3 worldPosition, float3 normal, float sunwardBias)
{
	if (Frame.ShadowCascadeCount == 0)
	{
		return 1.0f;
	}
	const float distanceToCamera = distance(worldPosition, Frame.CameraPosition);
	if (distanceToCamera >= Frame.ShadowDistance)
	{
		return 1.0f;
	}

	// A thin blade lit from behind must not shadow itself either: move towards the sun's side.
	const float3 sunSideNormal = (dot(normal, Frame.SunDirection) >= 0.0f) ? normal : -normal;
	worldPosition += Frame.SunDirection * sunwardBias;

	float3 coord;
	const uint cascade = FindShadowCascade(worldPosition, sunSideNormal, coord);
	if (cascade >= Frame.ShadowCascadeCount)
	{
		return 1.0f;
	}
	float lit = SampleShadowCascade(coord, cascade);

	// Near the cascade's edge, blend into the next cascade, so the step in sharpness is not a line.
	// The last cascade has nothing to blend into; the distance fade below ends it.
	const float margin = (Frame.ShadowSoftness + 1.0f) * Frame.ShadowInvResolution;
	const float blendBand = 0.08f;
	const float keep = saturate((GetCascadeInside(coord) - margin) / blendBand);
	const uint nextCascade = cascade + 1;
	if (keep < 1.0f && nextCascade < Frame.ShadowCascadeCount)
	{
		const float3 nextCoord = GetShadowCoordWithBias(worldPosition, sunSideNormal, nextCascade);
		if (GetCascadeInside(nextCoord) > margin && nextCoord.z > 0.0f)
		{
			lit = lerp(SampleShadowCascade(nextCoord, nextCascade), lit, keep);
		}
	}

	// Fade out towards the shadow distance, so its end is not a line across the pitch.
	const float fade = saturate((distanceToCamera - Frame.ShadowFadeStart) / max(Frame.ShadowDistance - Frame.ShadowFadeStart, 1.0f));
	return lerp(lit, 1.0f, fade);
}

/**
 * Debug view (DEBUG_MODE_CASCADES): a colour per cascade to multiply the lighting by. Red, green, blue,
 * yellow; white where there is no shadow map.
 */
float3 GetShadowCascadeTint(float3 worldPosition)
{
	if (Frame.ShadowCascadeCount == 0 || distance(worldPosition, Frame.CameraPosition) >= Frame.ShadowDistance)
	{
		return float3(1.0f, 1.0f, 1.0f);
	}
	float3 coord;
	const uint cascade = FindShadowCascade(worldPosition, float3(0.0f, 0.0f, 1.0f), coord);
	const float3 tints[4] = { float3(1.0f, 0.35f, 0.35f), float3(0.35f, 1.0f, 0.35f), float3(0.4f, 0.5f, 1.0f), float3(1.0f, 1.0f, 0.3f) };
	return (cascade < Frame.ShadowCascadeCount) ? tints[min(cascade, 3u)] : float3(1.0f, 1.0f, 1.0f);
}

#endif // SHADOWS_HLSLI
