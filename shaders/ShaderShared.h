// Shared between C++ and HLSL: the per-frame constant buffer and the types that make one header compile
// in both languages. C++ includes this through gpu/ShaderTypes.h, HLSL includes it directly.
//
// Constant buffer layout rules (HLSL packs into 16-byte rows): a member never crosses a 16-byte
// boundary. The structs below are ordered in groups of four floats so the C++ layout is identical; the
// static_asserts in gpu/ShaderTypes.h check the sizes.
//
// Matrices are row-major on both sides (shaders are compiled with -Zpr) and multiply row vectors:
// clip = mul(float4(position, 1), ViewProjection), the same as DirectXMath's v * M.

#ifndef SHADER_SHARED_H
#define SHADER_SHARED_H

#if defined(__cplusplus) && !defined(__HLSL_VERSION)
namespace ge::shader {
#endif

/** Debug view modes (FrameConstants::DebugMode). */
#define DEBUG_MODE_NONE			0
#define DEBUG_MODE_LOD			1	// grass coloured by its LOD
#define DEBUG_MODE_TILES		2	// grass coloured per tile
#define DEBUG_MODE_NORMALS		3	// shading normals
#define DEBUG_MODE_CASCADES		4	// shadow cascades: red, green, blue, yellow (Shadows.hlsli)
#define DEBUG_MODE_COUNT		5

/** Most shadow cascades (FrameConstants::ShadowViewProjection). */
#define SHADOW_MAX_CASCADES		4

/** Bound at b0 by every pass. */
struct FrameConstants
{
	float4x4 ViewProjection;		// world -> clip, reversed Z
	float4x4 CullViewProjection;	// the camera used for culling and LOD; differs only while culling is frozen
	float4 CullFrustumPlanes[6];	// planes of the culling camera: xyz = inward normal, w = distance; inside when dot(n, p) + w >= 0

	float3 CameraPosition;			// cm
	float Time;						// seconds

	float3 CullCameraPosition;
	float DeltaTime;

	float3 CameraRight;				// world direction of the screen's +X
	uint DebugMode;

	float3 SunDirection;			// unit vector towards the sun
	float Exposure;

	float3 SunColor;				// linear, already multiplied by intensity
	float PixelsPerCm;				// at a distance of 1 cm: size on screen in pixels = size / distance * PixelsPerCm

	float3 SkyColor;				// ambient light from above
	float Pad1;

	float3 GroundBounceColor;		// ambient light from below
	float Pad2;

	float2 ViewportSize;
	float2 InvViewportSize;

	// ---- Sun shadows (render/ShadowPass, shaders/Shadows.hlsli) ----
	float4x4 ShadowViewProjection[SHADOW_MAX_CASCADES];	// world -> a cascade's clip space (orthographic, reversed Z)
	float4 ShadowCascadeParams[SHADOW_MAX_CASCADES];		// x = size of one shadow-map texel in the world (cm)

	uint ShadowCascadeCount;		// 0 = no shadows
	float ShadowSoftness;			// filter radius, in texels
	float ShadowNormalBias;			// receivers move this many texels along their normal before the lookup
	float ShadowInvResolution;		// 1 / shadow map size

	float ShadowFadeStart;			// cm from the camera: shadows start fading out ...
	float ShadowDistance;			// ... and are gone here
	uint ShadowPass;				// 1 while drawing into the shadow map (no statistics, no shading)
	float ShadowGrassFade;			// cm: grass shadows on the grass and the ground fade out by here (GetGrassShadowBias)
};

/** The sky pass's own constants (b1 of SKY_ROOT_SIGNATURE; the frame constants are b0). */
struct SkyConstants
{
	float4x4 InvViewProjection;		// clip -> world: turns a pixel into the direction it looks in

	float3 ZenithColor;				// linear radiance straight up
	float SunDiscRadius;			// radians (the real sun is 0.0047; a game's is bigger to be seen)

	float3 HorizonColor;			// linear radiance along the horizon (lighter: more air to look through)
	float SunDiscBrightness;		// x SunColor
};

#if defined(__cplusplus) && !defined(__HLSL_VERSION)
} // namespace ge::shader
#endif

#endif // SHADER_SHARED_H
