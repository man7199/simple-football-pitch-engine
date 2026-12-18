// Every root signature of the engine, in HLSL's root signature language.
//
// A root signature is the list of inputs a set of shaders takes (constant buffers, buffers, textures)
// and where they come from. Writing them here instead of filling D3D12_ROOT_PARAMETER structs in C++
// keeps them next to the shaders and short. The C++ side compiles one with DXC's rootsig_1_1 target:
//
//   CompileRootSignature(L"RootSignatures.hlsli", L"GROUND_ROOT_SIGNATURE")
//
// This file holds only #defines, so compiling a root signature does not compile any shader code.
//
// Buffers are bound as root descriptors (their GPU address goes straight into the root signature), so
// they need no descriptor heap slots. The one texture, the grass memory, needs a descriptor table
// (two heap slots: its SRV and its UAV), and it is sampled with a WRAP sampler: the wrap is what makes
// the texture a ring buffer around the player (see GrassMemory.hlsl).

#ifndef ROOT_SIGNATURES_HLSLI
#define ROOT_SIGNATURES_HLSLI

// The sun's shadow map (Shadows.hlsli), for every pass that is lit by the sun: a descriptor table with
// its SRV (t8) and a comparison sampler (s8). Pixel shader only: the shadow map is only in
// PIXEL_SHADER_RESOURCE state while the scene is drawn. It is the last root parameter of each root
// signature that has it (the indices are below).
#define SHADOW_ROOT_PARAMETERS \
	"DescriptorTable(SRV(t8), visibility = SHADER_VISIBILITY_PIXEL), " \
	"StaticSampler(s8, filter = FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT, " \
		"addressU = TEXTURE_ADDRESS_CLAMP, addressV = TEXTURE_ADDRESS_CLAMP, addressW = TEXTURE_ADDRESS_CLAMP, " \
		"comparisonFunc = COMPARISON_GREATER_EQUAL, visibility = SHADER_VISIBILITY_PIXEL)"

// Sky: frame constants (b0) and sky constants (b1).
#define SKY_ROOT_SIGNATURE \
	"RootFlags(0), " \
	"CBV(b0), " \
	"CBV(b1)"

// Ground: frame constants (b0), grass constants (b1), the shadow map.
#define GROUND_ROOT_SIGNATURE \
	"RootFlags(0), " \
	"CBV(b0), " \
	"CBV(b1), " \
	SHADOW_ROOT_PARAMETERS

// Game objects (ball, players): vertex buffers, frame constants (b0), the object's constants (b1), a
// skinned mesh's bones and colours (b2, skinned draws only), the shadow map. The shadow pass uses it
// too, with no pixel shader (the shadow map table is then not set).
#define OBJECT_ROOT_SIGNATURE \
	"RootFlags(ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT), " \
	"CBV(b0), " \
	"CBV(b1), " \
	"CBV(b2, visibility = SHADER_VISIBILITY_VERTEX), " \
	SHADOW_ROOT_PARAMETERS

// Grass culling, generation, and the mesh shader path (amplification + mesh + pixel shader).
#define GRASS_COMPUTE_ROOT_SIGNATURE \
	"RootFlags(0), " \
	"CBV(b0), " \
	"CBV(b1), " \
	"RootConstants(num32BitConstants = 4, b2), " \
	"UAV(u0), " \
	"UAV(u1), " \
	"UAV(u2), " \
	"UAV(u3), " \
	"UAV(u4), " \
	"UAV(u5), " \
	"DescriptorTable(SRV(t0)), " \
	"StaticSampler(s0, filter = FILTER_MIN_MAG_MIP_LINEAR, addressU = TEXTURE_ADDRESS_WRAP, addressV = TEXTURE_ADDRESS_WRAP, addressW = TEXTURE_ADDRESS_WRAP), " \
	SHADOW_ROOT_PARAMETERS

// Grass drawn from a blade buffer (vertex + pixel shader).
// The blade buffer is only read by the vertex shader. Saying so matters: a root SRV visible to all
// stages must be in both NON_PIXEL_SHADER_RESOURCE and PIXEL_SHADER_RESOURCE state, and the debug
// layer checks that already when it is bound (root SRVs default to DATA_STATIC_WHILE_SET_AT_EXECUTE).
#define GRASS_DRAW_ROOT_SIGNATURE \
	"RootFlags(0), " \
	"CBV(b0), " \
	"CBV(b1), " \
	"RootConstants(num32BitConstants = 4, b2), " \
	"SRV(t0, visibility = SHADER_VISIBILITY_VERTEX), " \
	SHADOW_ROOT_PARAMETERS

// Grass memory update (UpdateMemoryCS): its constants (b0), this frame's stamps (t0, read straight from
// upload memory) and the memory texture as a UAV. A texture cannot be a root descriptor (only buffers
// can), so the texture goes through a descriptor table: one slot of the shader-visible heap.
#define GRASS_MEMORY_ROOT_SIGNATURE \
	"RootFlags(0), " \
	"CBV(b0), " \
	"SRV(t0), " \
	"DescriptorTable(UAV(u0))"

// Root parameter indices of the grass root signatures, the same order as above.
#define GRASS_ROOT_FRAME		0	// b0
#define GRASS_ROOT_GRASS		1	// b1
#define GRASS_ROOT_PASS			2	// b2: GrassPassConstants
#define GRASS_ROOT_BUFFER0		3	// u0 (compute root signature) or t0 (draw root signature); u1 is 4, and so on
#define GRASS_ROOT_MEMORY		9	// compute root signature: the memory texture's SRV table (t0)
#define GRASS_ROOT_SHADOW_DRAW	4	// draw root signature: the shadow map table (t8)
#define GRASS_ROOT_SHADOW_MESH	10	// compute root signature (mesh path): the shadow map table (t8)

#endif // ROOT_SIGNATURES_HLSLI
