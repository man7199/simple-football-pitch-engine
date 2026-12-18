// Game objects: the ball and the players. Plain lit meshes from vertex buffers, and skinned meshes
// (an imported player model bent by the game's bones, its colours from slots: SkinnedVS).
//
// Lighting matches the ground and the grass (same sun, same sky ambient, same tone map) so objects sit
// in the scene: Lambert diffuse, a normalised Blinn-Phong highlight, a little sky reflection at grazing
// angles (Fresnel), and darker shading close to the ground where the grass and the body block the sky.

#include "Common.hlsli"
#include "ObjectShared.h"
#include "Shadows.hlsli"

// Root signature: OBJECT_ROOT_SIGNATURE in RootSignatures.hlsli.

ConstantBuffer<ObjectConstants> Part : register(b1);	// one mesh part of a game object
ConstantBuffer<SkinConstants> Skin : register(b2);		// a skinned mesh's bones and colours (SkinnedVS only)

struct VertexInput
{
	float3 Position : POSITION;
	float3 Normal : NORMAL;
};

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 WorldPosition : POSITION0;
	float3 WorldNormal : NORMAL0;
	float3 LocalNormal : NORMAL1;	// for patterns that stick to the object (the ball's panels)
	float3 Albedo : COLOR0;			// the part's colour, or the skinned vertex's slot
};

VertexOutput MainVS(VertexInput input)
{
	const float3 worldPosition = mul(float4(input.Position, 1.0f), Part.World).xyz;

	VertexOutput output;
	output.Position = mul(float4(worldPosition, 1.0f), Frame.ViewProjection);
	output.WorldPosition = worldPosition;
	output.WorldNormal = mul(input.Normal, (float3x3)Part.NormalWorld);
	output.LocalNormal = input.Normal;
	output.Albedo = Part.BaseColor;
	return output;
}

// ---- Skinned meshes ----
//
// Linear blend skinning: each vertex follows up to four bones, its position the weighted average of
// where each bone would carry it. The bones come from the game every frame (a player model follows the
// code-driven figure's joints); the object's matrix then places the whole body in the world.

struct SkinnedInput
{
	float3 Position : POSITION;
	float3 Normal : NORMAL;
	uint4 Bones : BLENDINDICES;
	float4 Weights : BLENDWEIGHT;
	uint Region : REGION;
};

VertexOutput SkinnedVS(SkinnedInput input)
{
	float3 position = 0.0f;
	float3 normal = 0.0f;
	[unroll]
	for (uint i = 0; i < 4; ++i)
	{
		const float weight = input.Weights[i];
		const float4x4 bone = Skin.Bones[min(input.Bones[i], SKIN_MAX_BONES - 1)];
		position += weight * mul(float4(input.Position, 1.0f), bone).xyz;
		normal += weight * mul(input.Normal, (float3x3)bone);
	}
	const float3 worldPosition = mul(float4(position, 1.0f), Part.World).xyz;

	VertexOutput output;
	output.Position = mul(float4(worldPosition, 1.0f), Frame.ViewProjection);
	output.WorldPosition = worldPosition;
	output.WorldNormal = mul(normal, (float3x3)Part.NormalWorld);
	output.LocalNormal = normal;
	output.Albedo = Skin.Colors[min(input.Region, SKIN_REGION_COUNT - 1)].rgb;
	return output;
}

// ---- The football's panels ----
//
// A classic ball is a truncated icosahedron blown up into a sphere: 12 black pentagons and 20 white
// hexagons. Every face of the polyhedron is a plane at a known distance from the centre, with its
// centre direction as the normal. A ray from the centre in direction n meets face f's plane at
// distance d_f / dot(n, c_f); the face it meets first is the one the point lies on. So the panel is the
// face with the largest dot(n, c_f) / d_f, and the seams are where the best and second-best faces are
// almost tied. 32 dot products per pixel, no texture, sharp at any distance.
//
// Pentagon centres: the icosahedron's vertices. Hexagon centres: its face centres (= dodecahedron's vertices).

static const float3 kPentagonCentres[12] =
{
	float3(0.0f, 0.85065f, 0.52573f), float3(0.52573f, 0.0f, 0.85065f), float3(0.85065f, 0.52573f, 0.0f),
	float3(0.0f, 0.85065f, -0.52573f), float3(0.52573f, 0.0f, -0.85065f), float3(0.85065f, -0.52573f, 0.0f),
	float3(0.0f, -0.85065f, 0.52573f), float3(-0.52573f, 0.0f, 0.85065f), float3(-0.85065f, 0.52573f, 0.0f),
	float3(0.0f, -0.85065f, -0.52573f), float3(-0.52573f, 0.0f, -0.85065f), float3(-0.85065f, -0.52573f, 0.0f),
};

static const float3 kHexagonCentres[20] =
{
	float3(0.57735f, 0.57735f, 0.57735f), float3(0.57735f, 0.57735f, -0.57735f), float3(0.57735f, -0.57735f, 0.57735f), float3(0.57735f, -0.57735f, -0.57735f),
	float3(-0.57735f, 0.57735f, 0.57735f), float3(-0.57735f, 0.57735f, -0.57735f), float3(-0.57735f, -0.57735f, 0.57735f), float3(-0.57735f, -0.57735f, -0.57735f),
	float3(0.0f, 0.35682f, 0.93417f), float3(0.35682f, 0.93417f, 0.0f), float3(0.93417f, 0.0f, 0.35682f), float3(0.0f, 0.35682f, -0.93417f),
	float3(0.35682f, -0.93417f, 0.0f), float3(0.93417f, 0.0f, -0.35682f), float3(0.0f, -0.35682f, 0.93417f), float3(-0.35682f, 0.93417f, 0.0f),
	float3(-0.93417f, 0.0f, 0.35682f), float3(0.0f, -0.35682f, -0.93417f), float3(-0.35682f, -0.93417f, 0.0f), float3(-0.93417f, 0.0f, -0.35682f),
};

// Plane distances of the faces for edge length 1 (pentagon and hexagon inradius of the polyhedron).
static const float kPentagonDistance = 2.32744f;
static const float kHexagonDistance = 2.26728f;

float3 FootballAlbedo(float3 direction)
{
	float best = -1.0f;
	float second = -1.0f;
	bool bestIsPentagon = false;

	[unroll]
	for (uint p = 0; p < 12; ++p)
	{
		const float score = dot(direction, kPentagonCentres[p]) / kPentagonDistance;
		if (score > best)
		{
			second = best;
			best = score;
			bestIsPentagon = true;
		}
		else
		{
			second = max(second, score);
		}
	}
	[unroll]
	for (uint h = 0; h < 20; ++h)
	{
		const float score = dot(direction, kHexagonCentres[h]) / kHexagonDistance;
		if (score > best)
		{
			second = best;
			best = score;
			bestIsPentagon = false;
		}
		else
		{
			second = max(second, score);
		}
	}

	const float3 panel = bestIsPentagon ? float3(0.015f, 0.015f, 0.018f) : float3(0.78f, 0.78f, 0.76f);

	// Seam: a thin dark line where two panels meet, anti-aliased by its size on screen.
	const float gap = best - second;
	const float seamWidth = 0.0035f;
	const float pixel = max(fwidth(gap), 0.00001f);
	const float seam = 1.0f - smoothstep(seamWidth - pixel, seamWidth + pixel, gap);
	return lerp(panel, float3(0.10f, 0.10f, 0.10f), seam);
}

float4 MainPS(VertexOutput input) : SV_Target0
{
	const float3 normal = normalize(input.WorldNormal);
	const float3 toCamera = normalize(Frame.CameraPosition - input.WorldPosition);

	float3 albedo = input.Albedo;
	if (Part.Material == OBJECT_MATERIAL_FOOTBALL)
	{
		albedo = FootballAlbedo(normalize(input.LocalNormal));
	}

	// Sun: Lambert diffuse plus normalised Blinn-Phong (the (power + 8) / 8pi factor keeps the total
	// reflected energy the same as the highlight gets smaller and brighter). The shadow takes away
	// sunlight only; the sky still lights a shadowed surface.
	const float sunShadow = GetSunShadow(input.WorldPosition, normal, 0.0f);
	const float nDotL = saturate(dot(normal, Frame.SunDirection)) * sunShadow;
	const float3 halfVector = normalize(Frame.SunDirection + toCamera);
	const float specularPower = exp2(Part.Gloss * 9.0f + 2.0f);	// 4 (cloth) .. 2048 (polished)
	const float specular = (specularPower + 8.0f) / (8.0f * PI) * pow(saturate(dot(normal, halfVector)), specularPower) * 0.04f;

	// Close to the ground less sky reaches the surface (the grass, the legs, the ball itself block it).
	const float groundOcclusion = lerp(0.45f, 1.0f, saturate(input.WorldPosition.z / 35.0f));

	// Fresnel: at grazing angles every surface reflects some sky; shiny ones more.
	const float fresnel = 0.04f + 0.96f * pow(1.0f - saturate(dot(normal, toCamera)), 5.0f);

	float3 radiance = albedo * (Frame.SunColor * nDotL + GetAmbientLight(normal) * groundOcclusion);
	radiance += Frame.SunColor * specular * nDotL;
	radiance += Frame.SkyColor * fresnel * Part.Gloss * groundOcclusion;

	// Editor selection: an orange rim that pulses gently.
	if (Part.Highlight > 0.0f)
	{
		const float rim = pow(1.0f - saturate(dot(normal, toCamera)), 2.0f);
		const float pulse = 0.75f + 0.25f * sin(Frame.Time * 6.0f);
		radiance += float3(1.0f, 0.45f, 0.08f) * rim * pulse * Part.Highlight * 1.5f;
	}

	if (Frame.DebugMode == DEBUG_MODE_CASCADES)
	{
		radiance *= GetShadowCascadeTint(input.WorldPosition);
	}

	return float4(ToneMap(radiance), 1.0f);
}
