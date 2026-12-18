// Shared between C++ and HLSL: the per-draw constants of game objects (render/ObjectPass, Object.hlsl).

#ifndef OBJECT_SHARED_H
#define OBJECT_SHARED_H

#if defined(__cplusplus) && !defined(__HLSL_VERSION)
namespace ge::shader {
#endif

/** ObjectConstants::Material: how the pixel shader colours the surface. */
#define OBJECT_MATERIAL_PLAIN		0	// BaseColor everywhere
#define OBJECT_MATERIAL_FOOTBALL	1	// black and white panels of a classic ball, from the object-space normal

/** Bound at b1, once per mesh part. */
struct ObjectConstants
{
	float4x4 World;				// object -> world
	float4x4 NormalWorld;		// inverse transpose of World: keeps normals at right angles to the surface under non-uniform scale

	float3 BaseColor;			// linear
	uint Material;				// OBJECT_MATERIAL_*

	float Gloss;				// 0 = matt cloth, 1 = shiny ball
	float Highlight;			// 0..1, the editor's selection glow
	float Pad0;
	float Pad1;
};

/** Skinned meshes (render/SkinnedMesh): bones per mesh, colour slots per mesh. */
#define SKIN_MAX_BONES			16
#define SKIN_REGION_COUNT		8

/** Bound at b2 for a skinned draw, with ObjectConstants at b1 (World: the object's matrix). */
struct SkinConstants
{
	float4x4 Bones[SKIN_MAX_BONES];		// bind pose -> object space, per bone
	float4 Colors[SKIN_REGION_COUNT];	// linear rgb per SkinnedVertex::Region (w unused)
};

#if defined(__cplusplus) && !defined(__HLSL_VERSION)
} // namespace ge::shader
#endif

#endif // OBJECT_SHARED_H
