// Grass, step 1 of every frame: GPU tile culling.
//
// The Unreal version culled the 2.8 m tiles on the CPU and uploaded a list. Here the GPU does it, and
// also writes the arguments for the next passes itself, so the CPU never needs to know how many tiles
// or blades there are: it only records ExecuteIndirect calls that read those numbers from GPU memory.
//
//   ClearCountersCS        zero the counters
//   CullTilesCS            one thread per tile: frustum + distance test, pick a LOD, append to that LOD's list
//   BuildDispatchArgsCS    per LOD: how many thread groups blade generation needs (compute and mesh path)
//   BuildDrawArgsCS        after generation: instance counts for the two indirect draws

#include "grass/GrassCommon.hlsli"

RWByteAddressBuffer Counters : register(u0);			// see GRASS_COUNTER_* in GrassShared.h
RWStructuredBuffer<uint> TileLists : register(u1);		// NumLods lists of MaxTiles packed tiles
RWByteAddressBuffer DispatchArgs : register(u2);		// see GRASS_ARGS_GENERATE / GRASS_ARGS_MESH
RWByteAddressBuffer DrawArgs : register(u3);			// see GRASS_ARGS_DRAW_*

[numthreads(GRASS_COUNTER_SIZE / 4, 1, 1)]
void ClearCountersCS(uint threadIndex : SV_GroupIndex)
{
	Counters.Store(threadIndex * 4, 0u);
}

/** Is the box at least partly inside all six planes? Tests the corner furthest along each plane's normal. */
bool BoxInFrustum(float3 boxMin, float3 boxMax)
{
	[unroll]
	for (uint i = 0; i < 6; ++i)
	{
		const float4 plane = Frame.CullFrustumPlanes[i];
		const float3 farthest = float3(plane.x >= 0.0f ? boxMax.x : boxMin.x, plane.y >= 0.0f ? boxMax.y : boxMin.y, plane.z >= 0.0f ? boxMax.z : boxMin.z);
		if (dot(plane.xyz, farthest) + plane.w < 0.0f)
		{
			return false;
		}
	}
	return true;
}

[numthreads(GRASS_TILE_GROUP_SIZE, 1, 1)]
void CullTilesCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
	const uint tileIndex = dispatchThreadId.x;
	if (tileIndex >= Grass.MaxTiles)
	{
		return;
	}

	const uint2 tile = uint2(tileIndex % Grass.TilesX, tileIndex / Grass.TilesX);
	const float3 boxMin = float3(Grass.GridMin + float2(tile) * Grass.TileSize, 0.0f);
	const float3 boxMax = float3(boxMin.xy + Grass.TileSize, Grass.MaxBladeHeight);

	// Distance to the closest point of the tile. Blades pick their own LOD per blade with the same
	// formula, so using the closest point guarantees the tile is generated at a LOD that still contains
	// every blade that wants to be drawn.
	const float3 closest = clamp(Frame.CullCameraPosition, boxMin, boxMax);
	const float distanceToCamera = distance(closest, Frame.CullCameraPosition);
	if (GetLodDistance(distanceToCamera) > Grass.MaxDrawDistance || !BoxInFrustum(boxMin, boxMax))
	{
		return;
	}

	// ENDLESS between stands: the grass behind them is never seen, so its tiles are never made. The
	// tile's extent across the corridor: its centre's position plus the box's half size projected.
	if (HasCorridor())
	{
		const float2 side = GetCorridorSide();
		const float2 halfSize = 0.5f * (boxMax.xy - boxMin.xy);
		const float centre = dot(0.5f * (boxMin.xy + boxMax.xy), side) - Grass.CorridorCentre;
		const float extent = abs(side.x) * halfSize.x + abs(side.y) * halfSize.y;
		if (abs(centre) - extent > Grass.CorridorHalfWidth)
		{
			return;
		}
	}

	const uint lod = min((uint)GetContinuousLod(distanceToCamera), Grass.NumLods - 1);

	uint slot;
	Counters.InterlockedAdd(GRASS_COUNTER_TILES(lod), 1u, slot);
	TileLists[lod * Grass.MaxTiles + slot] = PackTile(tile);
}

[numthreads(GRASS_MAX_LODS, 1, 1)]
void BuildDispatchArgsCS(uint lod : SV_GroupIndex)
{
	const uint tileCount = (lod < Grass.NumLods) ? Counters.Load(GRASS_COUNTER_TILES(lod)) : 0u;
	const uint bladesPerSide = max(Grass.BladesPerSideLod0 >> lod, 1u);
	const uint bladesPerTile = bladesPerSide * bladesPerSide;

	// X = thread groups per tile, Y = tiles. A dispatch with Y = 0 simply does nothing.
	const uint generateGroups = (bladesPerTile + GRASS_GENERATE_GROUP_SIZE - 1) / GRASS_GENERATE_GROUP_SIZE;
	DispatchArgs.Store3(GRASS_ARGS_GENERATE(lod), uint3(generateGroups, tileCount, 1u));

	const uint amplificationGroups = (bladesPerTile + GRASS_AS_GROUP_SIZE - 1) / GRASS_AS_GROUP_SIZE;
	DispatchArgs.Store3(GRASS_ARGS_MESH(lod), uint3(amplificationGroups, tileCount, 1u));
}

[numthreads(1, 1, 1)]
void BuildDrawArgsCS()
{
	// The append counters can run past the buffer size; draw only what was stored.
	const uint nearCount = min(Counters.Load(GRASS_COUNTER_NEAR), Grass.MaxBladesNear);
	const uint farCount = min(Counters.Load(GRASS_COUNTER_FAR), Grass.MaxBladesFar);
	DrawArgs.Store4(GRASS_ARGS_DRAW_NEAR, uint4(GRASS_NEAR_VERTICES, nearCount, 0u, 0u));
	DrawArgs.Store4(GRASS_ARGS_DRAW_FAR, uint4(GRASS_FAR_VERTICES, farCount, 0u, 0u));
}
