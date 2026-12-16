// Grass, step 3 (compute path): draw the blades the generation pass stored.
//
// Two ExecuteIndirect draws, near blades (15 vertices) and far blades (7 vertices), each one instance
// per blade. No vertex or index buffer: the vertex shader reads the blade by SV_InstanceID and builds
// the vertex from SV_VertexID, as a triangle strip.

#include "grass/GrassBladeShape.hlsli"

StructuredBuffer<GrassBlade> Blades : register(t0);

GrassVertex MainVS(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
	const uint segments = (Pass.bFarBlades != 0) ? GRASS_FAR_SEGMENTS : GRASS_NEAR_SEGMENTS;
	return BuildGrassVertex(Blades[instanceId], vertexId, segments);
}

float4 MainPS(GrassVertex input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
	return ShadeGrass(input, isFrontFace);
}
