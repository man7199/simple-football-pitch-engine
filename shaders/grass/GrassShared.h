// Grass data shared between C++ (GrassRenderer) and HLSL: constants, the blade struct, and the layout
// of the GPU buffers that hold counts and indirect arguments.
//
// C++ includes this through gpu/ShaderTypes.h (for float2/float3/...), HLSL includes it directly.
// Keep every struct in rows of 16 bytes: see the note at the top of ShaderShared.h.

#ifndef GRASS_SHARED_H
#define GRASS_SHARED_H

#if defined(__cplusplus) && !defined(__HLSL_VERSION)
namespace ge::shader {
#endif

// ---- Sizes ----

// LODs 0 .. GRASS_MAX_LODS - 1. GrassSettings::NumLods (live, 1 .. this) says how many are used. The
// buffers below are always laid out for the maximum, so changing NumLods needs no new buffers. With 256
// blades per tile side at LOD 0, LOD 7 still has 2 x 2 blades per tile.
#define GRASS_MAX_LODS				8

#define GRASS_TILE_GROUP_SIZE		64		// threads of CullTilesCS: one tile each
#define GRASS_GENERATE_GROUP_SIZE	64		// threads of GenerateBladesCS: one blade each

// Blade geometry: pairs of vertices up the blade plus one tip vertex, drawn as a triangle strip.
#define GRASS_NEAR_SEGMENTS			7		// close to the camera: 15 vertices, 13 triangles
#define GRASS_FAR_SEGMENTS			3		// further away: 7 vertices, 5 triangles
#define GRASS_NEAR_VERTICES			(GRASS_NEAR_SEGMENTS * 2 + 1)
#define GRASS_FAR_VERTICES			(GRASS_FAR_SEGMENTS * 2 + 1)

// Mesh shader path.
#define GRASS_AS_GROUP_SIZE			32		// amplification shader: one blade per thread
#define GRASS_MS_GROUP_SIZE			128		// mesh shader threads
#define GRASS_MS_NEAR_BLADES		16		// near blades per mesh shader group: 240 vertices, 208 triangles
#define GRASS_MS_FAR_BLADES			32		// far blades per mesh shader group: 224 vertices, 160 triangles

// Grass memory (footprints, ball tracks, wear): a ring-buffer texture around the player.
#define GRASS_MEMORY_GROUP_SIZE		8		// UpdateMemoryCS: 8 x 8 texels per group
#define GRASS_MAX_STAMPS			128		// stamps per frame (ball track, footprints)

// ---- Counter buffer (RWByteAddressBuffer, byte offsets) ----
// Cleared at the start of every frame. Read back for the statistics in the title bar.
// The blade counters keep counting past the buffer capacity, so the CPU learns how much room was needed.
#define GRASS_COUNTER_TILES(lod)	((lod) * 4)					// visible tiles per LOD
#define GRASS_COUNTER_NEAR			(GRASS_MAX_LODS * 4)		// near blades appended
#define GRASS_COUNTER_FAR			(GRASS_MAX_LODS * 4 + 4)	// far blades appended
#define GRASS_COUNTER_SIZE			(GRASS_MAX_LODS * 4 + 16)	// a multiple of 16 bytes

// ---- Dispatch arguments (RWByteAddressBuffer, byte offsets) ----
// Written by BuildDispatchArgsCS, consumed by ExecuteIndirect. 3 uints (x, y, z) each.
#define GRASS_ARGS_GENERATE(lod)	((lod) * 12)							// compute path: GenerateBladesCS
#define GRASS_ARGS_MESH(lod)		(GRASS_MAX_LODS * 12 + (lod) * 12)		// mesh path: DispatchMesh
#define GRASS_DISPATCH_ARGS_SIZE	(GRASS_MAX_LODS * 24)

// ---- Draw arguments (RWByteAddressBuffer, byte offsets) ----
// D3D12_DRAW_ARGUMENTS: VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation.
#define GRASS_ARGS_DRAW_NEAR		0
#define GRASS_ARGS_DRAW_FAR			16
#define GRASS_DRAW_ARGS_SIZE		32

/**
 * One blade, written by the generation pass and read by the draw. 48 bytes.
 * The mesh shader path keeps these in the amplification shader's payload instead of a buffer.
 */
struct GrassBlade
{
	float3 Position;	// root, world space (cm)
	float Height;		// length (cm)
	float2 Facing;		// unit direction the blade leans towards
	float Width;		// at the root (cm)
	float Tilt;			// 0 = upright, 1 = lying flat
	float Bend;			// curvature
	float Hash;			// random value in [0, 1)
	float Wind;			// wind strength at the blade, drives the bobbing
	uint Packed;		// bits 0-7 brightness (0..255 -> 0..2), bit 8 stripe parity, bit 9 painted line,
						// bits 10-17 wear (memory), bits 18-25 dead (behind the dead zone)
};

/** All grass settings. Bound at b1. Filled from GrassSettings by GrassRenderer. */
struct GrassConstants
{
	float2 FieldMin;			// cm; the field is centred on the origin
	float2 FieldMax;

	float TileSize;				// cm
	uint TilesX;
	uint TilesY;
	uint MaxTiles;				// TilesX * TilesY; also the size of each LOD's tile list

	uint BladesPerSideLod0;		// power of two
	uint NumLods;
	float Lod0Distance;			// every blade is drawn up to this distance; each LOD doubles it
	float MaxDrawDistance;

	float WidthLodScale;		// how much blades widen per LOD to keep the coverage
	float NearDetailLod;		// blades below this continuous LOD use the 15-vertex shape
	uint MaxBladesNear;			// capacity of the near / far blade buffers
	uint MaxBladesFar;

	float CullMargin;			// turns a size in cm into a clip-space margin for the per-blade frustum test
	float MaxBladeHeight;		// for the tiles' bounding boxes
	float LineHalfWidth;		// painted pitch lines, cm
	float LodDistanceScale;		// distances are multiplied by this before LOD and draw-distance tests: < 1 when zoomed in

	float BladeHeight;
	float HeightVariation;
	float BladeWidth;
	float BaseTilt;

	float TiltVariation;
	float BaseBend;
	float NormalRounding;		// tilts the normal at the blade edges so a flat blade shades as if it were round
	float ViewThickening;		// widens blades seen edge-on so they do not shimmer

	float ClumpSize;			// cm between clump centres
	float ClumpPull;
	float ClumpHeightVariation;
	float ClumpFacing;

	float StripeWidth;			// mowing stripes, cm
	float MowStrength;
	float StripeContrast;
	float ColorVariation;

	float2 WindDirection;		// unit
	float WindStrength;
	float WindSpeed;			// cm/s the gusts travel

	float WindNoiseScale;		// 1 / gust size (1/cm)
	float BobAmplitude;
	float BobSpeed;
	float BobWaveNumber;		// radians per cm of the travelling bob wave

	float3 RootColor;			// linear albedo at the root
	float RootDarkening;		// light lost near the root (dense grass shadows itself), 0..1

	float3 TipColor;			// linear albedo at the tip
	float Translucency;			// sunlight passing through a blade from behind

	float3 GroundColor;			// albedo of the soil between the blades close up; far away the ground takes the grass's average look
	float SpecularStrength;

	float Glossiness;			// specular power
	uint Endless;				// 1: the tile grid follows the camera; no field edge, no painted lines
	float2 GridMin;				// cm; corner of tile (0, 0): the field's corner, or around the camera

	int2 GridTileOffset;		// world tile index of tile (0, 0). Blades are seeded by world tile, so a
								// blade stays put when the grid moves with the camera
	float2 DeadZoneNormal;		// unit run direction: points with dot(p, n) < DeadZoneDistance are dead

	float DeadZoneDistance;		// cm
	uint DeadZoneEnabled;
	float DeadZoneFade;			// cm over which the grass dies behind the line
	uint MemoryEnabled;

	float2 MemoryWindowMin;		// cm; the part of the world the memory holds now (texel aligned)
	float2 MemoryWindowMax;

	float MemoryInvWorldSize;	// 1 / (resolution x texel size): world cm -> wrapping texture coordinate
	float WornHeightScale;		// a fully worn blade keeps this much of its height
	float PressTilt;			// how flat a fully pressed blade lies (0..1)
	float CorridorCentre;		// the endless field between stands: the grass only grows where
								// |dot(p, CorridorSide) - CorridorCentre| <= CorridorHalfWidth

	float3 WornColor;			// linear albedo of worn grass (tips first)
	float CorridorHalfWidth;	// cm; 0: no corridor (grass on every side)

	float3 DeadColor;			// linear albedo of dead grass behind the dead zone
	uint FarSunLighting;		// 1: far grass brightens towards the sun and around the shadow point (GrassAverage)

	float SheenStrength;		// glow of far grass when looking towards the sun
	float HotspotStrength;		// brightening of far grass around the point opposite the sun (sun behind you)
	float2 CorridorSide;		// unit, across the corridor (along the stands' fronts' normal)
};

/**
 * One mark on the grass memory this frame: a capsule from Start to End (cm, on the ground) with a
 * radius. A rolling ball is a capsule from where it was to where it is; a footprint is a short capsule
 * from heel to toe. 48 bytes.
 */
struct GrassStamp
{
	float2 Start;
	float2 End;

	float Radius;		// cm
	float Press;		// 0..1: how flat the grass is pressed in the middle
	float Wear;			// added to the wear in the middle (soft towards the edge)
	float Pad0;

	float2 Lie;			// unit direction the pressed blades lie towards (the direction of motion)
	float2 Pad1;
};

/** Constants of UpdateMemoryCS (b0 of GRASS_MEMORY_ROOT_SIGNATURE). */
struct GrassMemoryConstants
{
	int2 OriginTexel;			// world texel index of the window's corner, this frame
	int2 PreviousOriginTexel;	// ... last frame: texels that left the window since then are recycled

	uint Resolution;			// texels per side (the texture is Resolution x Resolution)
	float TexelSize;			// cm
	float DeltaTime;			// seconds
	uint StampCount;

	float PressRecoveryTime;	// seconds for a press to fade to 37%
	uint Clear;					// 1: forget everything (a new run)
	float Pad0;
	float Pad1;
};

/** Root constants at b2: which LOD a dispatch works on, and which blade list a draw reads. */
struct GrassPassConstants
{
	uint Lod;
	uint bFarBlades;
	uint Pad0;
	uint Pad1;
};

#if defined(__cplusplus) && !defined(__HLSL_VERSION)
} // namespace ge::shader
#endif

#endif // GRASS_SHARED_H
