// Grass, step 2 (compute path): one thread per candidate blade.
//
// Launched once per LOD with ExecuteIndirect; the arguments come from BuildDispatchArgsCS:
// SV_GroupID.y picks the tile from that LOD's tile list, SV_GroupID.x and the thread pick the blade.
// Surviving blades are appended to the near or far blade buffer, which the draws then read.

#include "grass/GrassGenerateBlade.hlsli"

RWByteAddressBuffer Counters : register(u0);
RWStructuredBuffer<uint> TileLists : register(u1);
RWStructuredBuffer<GrassBlade> NearBlades : register(u4);
RWStructuredBuffer<GrassBlade> FarBlades : register(u5);

/**
 * Appends a blade with one atomic per wave instead of one per thread.
 *
 * A wave is the group of threads the GPU runs in lockstep (32 on NVIDIA). WaveActiveCountBits counts
 * how many of them want to append, the first one reserves that many slots with a single InterlockedAdd,
 * and every thread takes its slot from WavePrefixCountBits (how many threads before it want to append).
 * Tens of thousands of atomics on one counter become a few hundred.
 */
void AppendBladeWave(RWStructuredBuffer<GrassBlade> blades, uint counterOffset, uint capacity, bool append, GrassBlade blade)
{
	const uint waveCount = WaveActiveCountBits(append);
	if (waveCount == 0)
	{
		return;
	}

	uint waveBase = 0;
	if (WaveIsFirstLane())
	{
		Counters.InterlockedAdd(counterOffset, waveCount, waveBase);
	}
	waveBase = WaveReadLaneFirst(waveBase);

	if (append)
	{
		const uint index = waveBase + WavePrefixCountBits(append);
		if (index < capacity)
		{
			blades[index] = blade;
		}
	}
}

[numthreads(GRASS_GENERATE_GROUP_SIZE, 1, 1)]
void GenerateBladesCS(uint3 groupId : SV_GroupID, uint groupThread : SV_GroupIndex)
{
	const uint lod = Pass.Lod;
	const uint2 tile = UnpackTile(TileLists[lod * Grass.MaxTiles + groupId.y]);
	const uint localIndex = groupId.x * GRASS_GENERATE_GROUP_SIZE + groupThread;

	GrassBlade blade;
	float continuousLod;
	const bool keep = GenerateBlade(lod, tile, localIndex, blade, continuousLod);

	// Close blades get the 15-vertex shape, the rest the 7-vertex one.
	const bool isNear = keep && continuousLod < Grass.NearDetailLod;
	const bool isFar = keep && !isNear;

	// Every thread reaches these calls (no early return above), which the wave functions rely on.
	AppendBladeWave(NearBlades, GRASS_COUNTER_NEAR, Grass.MaxBladesNear, isNear, blade);
	AppendBladeWave(FarBlades, GRASS_COUNTER_FAR, Grass.MaxBladesFar, isFar, blade);
}
