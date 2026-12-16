// Grass: constants, root signatures and the noise / clump helpers shared by all grass shaders.
// Based on "Procedural Grass in Ghost of Tsushima" (Eric Wohllaib, GDC 2021), ported from the UE5 plugin.

#ifndef GRASS_COMMON_HLSLI
#define GRASS_COMMON_HLSLI

#include "Common.hlsli"
#include "grass/GrassShared.h"

// The root signatures (GRASS_COMPUTE_ROOT_SIGNATURE, GRASS_DRAW_ROOT_SIGNATURE) are in RootSignatures.hlsli.
#include "RootSignatures.hlsli"

ConstantBuffer<GrassConstants> Grass : register(b1);
ConstantBuffer<GrassPassConstants> Pass : register(b2);

// ---- Noise ----

/** A random unit vector per grid corner. */
float2 GradientAt(int2 corner)
{
	const float angle = HashToFloat(Hash2D(uint2(corner))) * (2.0f * PI);
	return float2(cos(angle), sin(angle));
}

/**
 * Gradient noise (Perlin's improved noise in 2D), roughly -1..1.
 *
 * The Unreal version used value noise, which blends random values on a square grid: its blobs line up
 * with the grid and look like rounded squares. Gradient noise blends random slopes instead, which gives
 * round, irregular gusts with no visible grid.
 */
float GradientNoise(float2 p)
{
	const int2 cell = int2(floor(p));
	const float2 f = p - floor(p);
	// Quintic fade: smooth first and second derivatives, so no creases between cells.
	const float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);

	const float a = dot(GradientAt(cell), f);
	const float b = dot(GradientAt(cell + int2(1, 0)), f - float2(1.0f, 0.0f));
	const float c = dot(GradientAt(cell + int2(0, 1)), f - float2(0.0f, 1.0f));
	const float d = dot(GradientAt(cell + int2(1, 1)), f - float2(1.0f, 1.0f));
	return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y) * 1.4142f;
}

/** Wind strength 0..1 at a point: two octaves of noise drifting along the wind direction. */
float GetWindNoise(float2 position, float time)
{
	const float2 uv = position * Grass.WindNoiseScale - Grass.WindDirection * (time * Grass.WindSpeed * Grass.WindNoiseScale);
	// The second octave is rotated by about 37 degrees so the two grids never line up.
	const float2x2 rotation = float2x2(0.8f, -0.6f, 0.6f, 0.8f);
	const float noise = GradientNoise(uv) * 0.65f + GradientNoise(mul(uv, rotation) * 2.7f + 31.4f) * 0.35f;
	return saturate(noise * 0.5f + 0.5f);
}

// ---- Clumps ----

/**
 * Voronoi clumps: grass grows in tufts. Clump centres sit on a jittered grid; a blade belongs to the
 * nearest centre. Returns that centre and a seed for the clump's random values.
 */
void FindClump(float2 position, float clumpSize, out float2 center, out uint seed)
{
	const float2 scaled = position / max(clumpSize, 1.0f);
	const int2 baseCell = int2(floor(scaled));

	float bestDistanceSquared = 1e20f;
	center = position;
	seed = 0;

	[unroll]
	for (int y = -1; y <= 1; ++y)
	{
		[unroll]
		for (int x = -1; x <= 1; ++x)
		{
			const int2 cell = baseCell + int2(x, y);
			const uint cellSeed = Hash2D(uint2(cell) + 0x51ed270bu);
			const float2 clumpPoint = (float2(cell) + float2(Rand(cellSeed, 0), Rand(cellSeed, 1))) * clumpSize;
			const float2 delta = clumpPoint - position;
			const float distanceSquared = dot(delta, delta);
			if (distanceSquared < bestDistanceSquared)
			{
				bestDistanceSquared = distanceSquared;
				center = clumpPoint;
				seed = cellSeed;
			}
		}
	}
}

/**
 * Distance as the LOD system sees it. The LOD distances are tuned for the editor camera's 60 degree
 * field of view; a zoomed-in camera (the 32 degree TV camera) shows things twice as big, so they need
 * the detail of something twice as close. Scaling the distance by tan(fov / 2) / tan(30 degrees) keeps
 * the blades' size on screen, not in the world, deciding the LOD.
 */
float GetLodDistance(float distanceToCamera)
{
	return distanceToCamera * Grass.LodDistanceScale;
}

/** The continuous LOD of a point: 0 up to Lod0Distance, +1 each time the distance doubles. */
float GetContinuousLod(float distanceToCamera)
{
	return max(log2(max(GetLodDistance(distanceToCamera), 1.0f) / Grass.Lod0Distance), 0.0f);
}

/**
 * The endless field between stands (ENDLESS, and FREE PLAY on the endless field): the grass only grows
 * in the band between the stands' fronts. dot(p, GetCorridorSide()) - CorridorCentre is how far a point
 * is across the band from its centre line (cm, signed).
 */
bool HasCorridor()
{
	return Grass.CorridorHalfWidth > 0.0f;
}

float2 GetCorridorSide()
{
	return Grass.CorridorSide;
}

/** Tile coordinates are stored as x | (y << 16) in the tile lists. */
uint PackTile(uint2 tile)
{
	return tile.x | (tile.y << 16);
}

uint2 UnpackTile(uint packed)
{
	return uint2(packed & 0xffffu, packed >> 16);
}

#endif // GRASS_COMMON_HLSLI
