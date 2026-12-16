// Grass memory: footprints, ball tracks and wear, kept in a ring-buffer texture around the player.
//
// The texture is Resolution x Resolution texels of TexelSize cm (2048 x 5 cm = 102 m by default),
// RGBA16F: R = press 0..1, GB = the direction pressed blades lie towards, A = wear 0..1.
//
// Ring buffer: world texel w is always stored at texel (w mod Resolution). The window (the part of the
// world the texture holds) is centred on the player and moves with him in whole texels, but no data
// ever moves: a texel that leaves the window on one side is simply reused for the ground entering it
// on the other side. Grass generation samples the texture with a WRAP sampler at world position /
// window size, which is that same "mod Resolution", so it needs no idea where the window is either.
// In ENDLESS the window is pushed ahead of the player, so the texels that get recycled are the ones
// the dead zone has already swallowed.
//
// UpdateMemoryCS runs over every texel once a frame (before grass culling):
//   1. a texel that holds a different piece of ground than last frame (it was recycled) starts empty
//   2. press fades (footprints recover in a few seconds); wear stays
//   3. this frame's stamps press and wear the grass under them
//
// Ported from the UE plugin's GrassMemory.usf, where the texture covered the fixed pitch instead.

#include "grass/GrassShared.h"

// Root signature: GRASS_MEMORY_ROOT_SIGNATURE in RootSignatures.hlsli.
ConstantBuffer<GrassMemoryConstants> Memory : register(b0);
StructuredBuffer<GrassStamp> Stamps : register(t0);
RWTexture2D<float4> MemoryTexture : register(u0);

/** a mod n, always 0 .. n-1 (HLSL's % keeps the sign of a). */
int2 PositiveMod(int2 a, int n)
{
	return ((a % n) + n) % n;
}

/** The world texel a storage texel stands for when the window's corner is at origin. */
int2 WorldTexelOf(int2 storage, int2 origin, int n)
{
	return origin + PositiveMod(storage - origin, n);
}

[numthreads(GRASS_MEMORY_GROUP_SIZE, GRASS_MEMORY_GROUP_SIZE, 1)]
void UpdateMemoryCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
	if (any(dispatchThreadId.xy >= Memory.Resolution))
	{
		return;
	}

	const int n = (int)Memory.Resolution;
	const int2 storage = int2(dispatchThreadId.xy);
	const int2 worldTexel = WorldTexelOf(storage, Memory.OriginTexel, n);
	const int2 previousWorldTexel = WorldTexelOf(storage, Memory.PreviousOriginTexel, n);

	float4 value = MemoryTexture[storage];

	// 1. Recycled: this texel held ground that is now outside the window, and now holds new ground.
	if (Memory.Clear != 0 || any(worldTexel != previousWorldTexel))
	{
		value = float4(0.0f, 0.0f, 0.0f, 0.0f);
	}

	// 2. Pressed grass stands up again; wear stays.
	value.r *= exp(-Memory.DeltaTime / max(Memory.PressRecoveryTime, 0.01f));

	// 3. Stamps.
	const float2 p = (float2(worldTexel) + 0.5f) * Memory.TexelSize;
	for (uint i = 0; i < Memory.StampCount; ++i)
	{
		const GrassStamp stamp = Stamps[i];

		// Nearest point of the capsule's centre line.
		const float2 ab = stamp.End - stamp.Start;
		const float t = saturate(dot(p - stamp.Start, ab) / max(dot(ab, ab), 0.0001f));
		const float2 nearest = stamp.Start + ab * t;
		const float d = distance(p, nearest);
		if (d >= stamp.Radius)
		{
			continue;
		}

		// A round profile: full in the middle, soft at the rim (a ball or a sole pressing into grass).
		const float r = d / stamp.Radius;
		const float amount = sqrt(1.0f - r * r);

		// Press only grows: a harder stamp replaces a softer one, so a footprint keeps its shape while it
		// fades instead of being smudged by a light touch.
		const float press = amount * stamp.Press;
		if (press > value.r)
		{
			// Blades lie away from the centre line, combed along the motion the faster it was (the CPU
			// scales Lie by speed: length 0 = standing, 1 = fast).
			float2 outward = p - nearest;
			const float outwardLength = length(outward);
			outward = outwardLength > 0.001f ? outward / outwardLength : float2(1.0f, 0.0f);
			const float2 lie = outward * (1.0f - saturate(length(stamp.Lie))) + stamp.Lie;
			const float lieLength = length(lie);
			value.gb = lieLength > 0.001f ? lie / lieLength : outward;
			value.r = press;
		}
		value.a = saturate(value.a + amount * stamp.Wear);
	}

	MemoryTexture[storage] = value;
}
