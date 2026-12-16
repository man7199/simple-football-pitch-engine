// Shared by every shader: the frame constants, lighting helpers and the final colour transform.

#ifndef COMMON_HLSLI
#define COMMON_HLSLI

#include "ShaderShared.h"

#define PI 3.14159265f

ConstantBuffer<FrameConstants> Frame : register(b0);

/**
 * Ambient light from the sky above and the ground below. A cheap stand-in for real indirect light:
 * surfaces facing up get the sky colour, surfaces facing down the light bounced off the ground.
 */
float3 GetAmbientLight(float3 normal)
{
	return lerp(Frame.GroundBounceColor, Frame.SkyColor, saturate(normal.z * 0.5f + 0.5f));
}

/**
 * Filmic tone mapping (Krzysztof Narkowicz's fit of the ACES curve). Lighting is computed in linear
 * HDR values; this squeezes them into 0..1 with a soft shoulder instead of clipping bright areas.
 * The back buffer's sRGB view then applies the gamma curve.
 */
float3 ToneMap(float3 color)
{
	color *= Frame.Exposure;
	const float a = 2.51f;
	const float b = 0.03f;
	const float c = 2.43f;
	const float d = 0.59f;
	const float e = 0.14f;
	return saturate((color * (a * color + b)) / (color * (c * color + d) + e));
}

/** Cheap integer hash (Chris Wellons' "lowbias32"), good enough for placement and colour noise. */
uint HashUint(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

uint Hash2D(uint2 p)
{
	return HashUint(p.x ^ HashUint(p.y + 0x9e3779b9u));
}

/** [0, 1) from the low 24 bits, which a float holds exactly. */
float HashToFloat(uint h)
{
	return (float)(h & 0x00ffffffu) / 16777216.0f;
}

/** Independent random value in [0, 1) for a seed and a channel number. */
float Rand(uint seed, uint channel)
{
	return HashToFloat(HashUint(seed + channel * 0x9e3779b9u));
}

/** A colour per integer, for debug views. */
float3 DebugColor(uint index)
{
	const uint h = HashUint(index + 17u);
	return float3(HashToFloat(h), HashToFloat(h >> 8), HashToFloat(h >> 16)) * 0.8f + 0.2f;
}

#endif // COMMON_HLSLI
