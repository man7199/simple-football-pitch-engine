// The sky: drawn first, over the whole screen, and everything else is drawn over it.
//
// One triangle covers the screen. Each pixel turns its screen position back into the direction it
// looks in (InvViewProjection) and colours it:
//   - a gradient from a hazy, light horizon to a deeper blue overhead (more air to look through
//     towards the horizon scatters more light)
//   - a glow around the sun (light scattered forwards by the haze), so the light on the grass has a
//     visible source
//   - the sun's disc, anti-aliased by the size of a pixel
//   - below the horizon, where no ground is drawn, a dim haze instead of more sky
//
// The sun is FrameConstants.SunDirection, the same one that lights the ground, the grass and the objects.

#include "Common.hlsli"

ConstantBuffer<SkyConstants> Sky : register(b1);

struct VertexOutput
{
	float4 Position : SV_Position;
	float2 Clip : TEXCOORD0;
};

VertexOutput MainVS(uint vertexId : SV_VertexID)
{
	// One triangle larger than the screen: (-1,-1) (3,-1) (-1,3). The part outside is clipped.
	const float2 clip = float2((vertexId == 1) ? 3.0f : -1.0f, (vertexId == 2) ? 3.0f : -1.0f);
	VertexOutput output;
	output.Position = float4(clip, 0.0f, 1.0f);
	output.Clip = clip;
	return output;
}

/** The direction a point of the screen looks in. Reversed Z: depth 1 is the near plane, always finite. */
float3 GetViewDirection(float2 clip)
{
	const float4 nearPoint = mul(float4(clip, 1.0f, 1.0f), Sky.InvViewProjection);
	return normalize(nearPoint.xyz / nearPoint.w - Frame.CameraPosition);
}

float4 MainPS(VertexOutput input) : SV_Target0
{
	const float3 direction = GetViewDirection(input.Clip);
	const float3 toSun = Frame.SunDirection;
	const float sunCos = dot(direction, toSun);

	// Horizon to zenith. The power makes the light band at the horizon narrow, as in a clear sky.
	float3 radiance = lerp(Sky.HorizonColor, Sky.ZenithColor, pow(saturate(direction.z), 0.45f));

	// Glow around the sun: a wide faint halo (tens of degrees) and a tight bright one (a few degrees).
	const float towardsSun = saturate(sunCos);
	radiance += Frame.SunColor * (0.04f * pow(towardsSun, 8.0f) + 0.5f * pow(towardsSun, 512.0f));

	// The disc. Its edge is smoothed over one pixel (1 / PixelsPerCm is a pixel's angle at the centre
	// of the screen, in radians).
	const float angleToSun = acos(clamp(sunCos, -1.0f, 1.0f));
	const float pixelAngle = 1.0f / Frame.PixelsPerCm;
	const float disc = 1.0f - smoothstep(Sky.SunDiscRadius - pixelAngle, Sky.SunDiscRadius + pixelAngle, angleToSun);
	radiance += Frame.SunColor * Sky.SunDiscBrightness * disc;

	// Below the horizon there is ground (the pitch, the endless field), but not everywhere: past its
	// edge show a dim haze, and no sun.
	const float belowHorizon = smoothstep(0.0f, -0.02f, direction.z);
	radiance = lerp(radiance, Sky.HorizonColor * 0.45f, belowHorizon);

	return float4(ToneMap(radiance), 1.0f);
}
