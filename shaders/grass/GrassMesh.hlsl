// Grass, mesh shader path: generation and drawing in one graphics pipeline, with no blade buffer.
//
// The compute path writes every blade to memory (48 bytes each, about 30 MB for a typical view) and
// the vertex shader reads it back. Here the blades never leave the chip:
//
//   GrassAS (amplification shader)  one thread per candidate blade, exactly like GenerateBladesCS.
//                                   The surviving blades go into the payload (on-chip memory), near
//                                   ones first, and the group launches just enough mesh shader groups.
//   GrassMS (mesh shader)           turns up to 16 near or 32 far blades from the payload into vertices
//                                   and triangles.
//   MainPS (GrassDraw.hlsl)         the same pixel shader as the compute path.
//
// The sun's shadow map uses the same two shaders with no pixel shader (GrassRenderer::RecordShadow):
// the frame constants then hold the sun's view instead of the camera's, and the blades cast shadows.
//
// Launched once per LOD with ExecuteIndirect(DispatchMesh), with the arguments from BuildDispatchArgsCS.

#include "grass/GrassGenerateBlade.hlsli"
#include "grass/GrassBladeShape.hlsli"

RWByteAddressBuffer Counters : register(u0);
RWStructuredBuffer<uint> TileLists : register(u1);

/**
 * Handed from one amplification group to the mesh shader groups it launches.
 *
 * The blades are stored as plain uint4s (3 per blade) instead of an array of GrassBlade structs: the
 * DXC in the Windows SDK crashed ("llvm::cast<X>() argument of incompatible type") on a payload holding
 * an array of structs. Packing by hand also makes the payload layout explicit.
 */
struct GrassPayload
{
	uint4 BladeData[GRASS_AS_GROUP_SIZE * 3];	// near blades first, then far blades; see PackBlade
	uint NearCount;
	uint FarCount;
	uint NearGroups;							// the first NearGroups mesh groups draw near blades
	uint Pad;
};

/** GrassBlade (12 values) as three uint4: asuint keeps the float bits exactly. */
void PackBlade(GrassBlade blade, out uint4 a, out uint4 b, out uint4 c)
{
	a = uint4(asuint(blade.Position), asuint(blade.Height));
	b = uint4(asuint(blade.Facing), asuint(blade.Width), asuint(blade.Tilt));
	c = uint4(asuint(blade.Bend), asuint(blade.Hash), asuint(blade.Wind), blade.Packed);
}

GrassBlade UnpackBlade(uint4 a, uint4 b, uint4 c)
{
	GrassBlade blade;
	blade.Position = asfloat(a.xyz);
	blade.Height = asfloat(a.w);
	blade.Facing = asfloat(b.xy);
	blade.Width = asfloat(b.z);
	blade.Tilt = asfloat(b.w);
	blade.Bend = asfloat(c.x);
	blade.Hash = asfloat(c.y);
	blade.Wind = asfloat(c.z);
	blade.Packed = c.w;
	return blade;
}

groupshared GrassPayload s_Payload;
groupshared uint s_NearCount;
groupshared uint s_FarCount;

[numthreads(GRASS_AS_GROUP_SIZE, 1, 1)]
void GrassAS(uint3 groupId : SV_GroupID, uint groupThread : SV_GroupIndex)
{
	if (groupThread == 0)
	{
		s_NearCount = 0;
		s_FarCount = 0;
	}
	GroupMemoryBarrierWithGroupSync();

	const uint lod = Pass.Lod;
	const uint2 tile = UnpackTile(TileLists[lod * Grass.MaxTiles + groupId.y]);
	const uint localIndex = groupId.x * GRASS_AS_GROUP_SIZE + groupThread;

	GrassBlade blade;
	float continuousLod;
	const bool keep = GenerateBlade(lod, tile, localIndex, blade, continuousLod);
	const bool isNear = keep && continuousLod < Grass.NearDetailLod;
	const bool isFar = keep && !isNear;

	// Compact the surviving blades into the payload: near ones at the front, far ones after them.
	// Group shared atomics, not wave intrinsics, so it works whatever the wave size of the GPU.
	uint slot = 0;
	if (isNear)
	{
		InterlockedAdd(s_NearCount, 1u, slot);
	}
	GroupMemoryBarrierWithGroupSync();

	const uint nearCount = s_NearCount;
	if (isFar)
	{
		InterlockedAdd(s_FarCount, 1u, slot);
		slot += nearCount;
	}
	if (keep)
	{
		uint4 a;
		uint4 b;
		uint4 c;
		PackBlade(blade, a, b, c);
		s_Payload.BladeData[slot * 3 + 0] = a;
		s_Payload.BladeData[slot * 3 + 1] = b;
		s_Payload.BladeData[slot * 3 + 2] = c;
	}
	GroupMemoryBarrierWithGroupSync();

	const uint farCount = s_FarCount;
	const uint nearGroups = (nearCount + GRASS_MS_NEAR_BLADES - 1) / GRASS_MS_NEAR_BLADES;
	const uint farGroups = (farCount + GRASS_MS_FAR_BLADES - 1) / GRASS_MS_FAR_BLADES;

	if (groupThread == 0)
	{
		s_Payload.NearCount = nearCount;
		s_Payload.FarCount = farCount;
		s_Payload.NearGroups = nearGroups;
		s_Payload.Pad = 0;

		// Statistics only (the title bar shows them). The shadow pass runs these shaders again for the
		// same blades: it must not count them twice.
		if (nearCount > 0 && Frame.ShadowPass == 0)
		{
			Counters.InterlockedAdd(GRASS_COUNTER_NEAR, nearCount);
		}
		if (farCount > 0 && Frame.ShadowPass == 0)
		{
			Counters.InterlockedAdd(GRASS_COUNTER_FAR, farCount);
		}
	}
	GroupMemoryBarrierWithGroupSync();

	// Called exactly once by the whole group. Zero groups when nothing survived.
	DispatchMesh(nearGroups + farGroups, 1, 1, s_Payload);
}

[outputtopology("triangle")]
[numthreads(GRASS_MS_GROUP_SIZE, 1, 1)]
void GrassMS(
	uint groupThread : SV_GroupIndex,
	uint3 groupId : SV_GroupID,
	in payload GrassPayload meshPayload,
	out vertices GrassVertex outVertices[256],
	out indices uint3 outTriangles[256])
{
	// Which blades this group draws, and at which detail.
	const bool isNearGroup = groupId.x < meshPayload.NearGroups;
	uint first;
	uint count;
	uint segments;
	if (isNearGroup)
	{
		first = groupId.x * GRASS_MS_NEAR_BLADES;
		count = min((uint)GRASS_MS_NEAR_BLADES, meshPayload.NearCount - first);
		segments = GRASS_NEAR_SEGMENTS;
	}
	else
	{
		const uint farGroup = groupId.x - meshPayload.NearGroups;
		first = meshPayload.NearCount + farGroup * GRASS_MS_FAR_BLADES;
		count = min((uint)GRASS_MS_FAR_BLADES, meshPayload.NearCount + meshPayload.FarCount - first);
		segments = GRASS_FAR_SEGMENTS;
	}

	const uint verticesPerBlade = segments * 2 + 1;
	const uint trianglesPerBlade = segments * 2 - 1;
	const uint vertexCount = count * verticesPerBlade;
	const uint triangleCount = count * trianglesPerBlade;

	// Must come before any output is written, from every thread with the same values.
	SetMeshOutputCounts(vertexCount, triangleCount);

	for (uint vertexIndex = groupThread; vertexIndex < vertexCount; vertexIndex += GRASS_MS_GROUP_SIZE)
	{
		const uint bladeInGroup = vertexIndex / verticesPerBlade;
		const uint vertexInBlade = vertexIndex - bladeInGroup * verticesPerBlade;
		const uint bladeIndex = first + bladeInGroup;
		const GrassBlade blade = UnpackBlade(meshPayload.BladeData[bladeIndex * 3 + 0], meshPayload.BladeData[bladeIndex * 3 + 1], meshPayload.BladeData[bladeIndex * 3 + 2]);
		outVertices[vertexIndex] = BuildGrassVertex(blade, vertexInBlade, segments);
	}

	// The same triangle strip as the compute path, written out as a triangle list.
	// ("triangle" is an HLSL keyword, hence triangleIndex.)
	for (uint triangleIndex = groupThread; triangleIndex < triangleCount; triangleIndex += GRASS_MS_GROUP_SIZE)
	{
		const uint bladeInGroup = triangleIndex / trianglesPerBlade;
		const uint triangleInBlade = triangleIndex - bladeInGroup * trianglesPerBlade;
		const uint firstVertex = bladeInGroup * verticesPerBlade + triangleInBlade;
		outTriangles[triangleIndex] = uint3(firstVertex, firstVertex + 1, firstVertex + 2);
	}
}
