// The ground under the grass: one big quad with the mowing stripes and the painted lines.
//
// It has two looks, blended by distance:
//   - close up it is the soil between the blades (GroundColor, plain sunlight), darker than the grass
//   - from where the blades are only a few pixels tall it IS the grass: the same average colour and
//     light as the far blades (GrassAverage.hlsli), with the same stripes and lines. The gaps between
//     the sparse far blades then show grass, not darker soil, and where the blades fade out (MaxDrawDistance)
//     nothing changes on screen. Without this the far field was a mix of bright blades and dark soil that
//     changed as the camera moved.

#include "Common.hlsli"
#include "Shadows.hlsli"
#include "PitchMarkings.hlsli"
#include "MowingStripes.hlsli"
#include "grass/GrassShared.h"

// Root signature: GROUND_ROOT_SIGNATURE in RootSignatures.hlsli.

ConstantBuffer<GrassConstants> Grass : register(b1);

#include "grass/GrassAverage.hlsli"

// The quad reaches this far past the field on every side (cm).
static const float kBorder = 4000.0f;
// On the endless field the quad follows the camera and reaches this far from it (cm).
static const float kEndlessReach = 200000.0f;

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 WorldPosition : POSITION0;
};

VertexOutput MainVS(uint vertexId : SV_VertexID)
{
	// Two triangles from SV_VertexID, no vertex buffer: corners (0,0) (1,0) (0,1) and (1,0) (1,1) (0,1).
	const uint corners[6] = { 0, 1, 2, 1, 3, 2 };
	const uint corner = corners[vertexId];
	const float2 uv = float2(corner & 1, corner >> 1);

	const float2 minCorner = (Grass.Endless != 0) ? Frame.CameraPosition.xy - kEndlessReach : Grass.FieldMin - kBorder;
	const float2 maxCorner = (Grass.Endless != 0) ? Frame.CameraPosition.xy + kEndlessReach : Grass.FieldMax + kBorder;
	const float3 worldPosition = float3(lerp(minCorner, maxCorner, uv), 0.0f);

	VertexOutput output;
	output.Position = mul(float4(worldPosition, 1.0f), Frame.ViewProjection);
	output.WorldPosition = worldPosition;
	return output;
}

float4 MainPS(VertexOutput input) : SV_Target0
{
	const float2 p = input.WorldPosition.xy;
	const bool endless = Grass.Endless != 0;
	const bool onField = endless || (all(p >= Grass.FieldMin) && all(p <= Grass.FieldMax));

	// Mowing stripes: the same bands and brightness as the blades (see GenerateBlade), averaged over the
	// pixel (fwidth = how much u changes per pixel) so the far field shows no moire (MowingStripes.hlsli).
	const float stripeU = p.x - Grass.FieldMin.x;
	const float stripe = GetFilteredStripe(stripeU, Grass.StripeWidth, fwidth(stripeU));
	const float stripeBrightness = 1.0f + stripe * Grass.StripeContrast * 0.5f;

	// The two looks' albedos: soil, and the grass's average.
	float3 soil = Grass.GroundColor * (onField ? stripeBrightness : 0.8f);
	float3 grass = GetAverageGrassAlbedo(stripeBrightness);

	// Painted lines, anti-aliased by their width in pixels (fwidth = how much p changes per pixel).
	// The endless field has none. On the grass look they are the painted blades' average.
	if (!endless)
	{
		const float lineDistance = PitchLineDistance(p, Grass.FieldMax);
		const float pixel = max(fwidth(lineDistance), 0.001f);
		const float lineMask = 1.0f - smoothstep(Grass.LineHalfWidth - pixel, Grass.LineHalfWidth + pixel, lineDistance);
		soil = lerp(soil, kPaintTipColor, lineMask);
		grass = lerp(grass, lerp(kPaintRootColor, kPaintTipColor, kAverageBladeHeight), lineMask);
	}

	// Dead zone (ENDLESS): scorched ground behind the line, and a glowing red edge on it. The dead blades
	// go ash-brown the same way (GrassBladeShape: DeadColor x 0.6 at the root .. 1 at the tip).
	float3 glow = float3(0.0f, 0.0f, 0.0f);
	if (Grass.DeadZoneEnabled != 0)
	{
		const float depth = Grass.DeadZoneDistance - dot(p, Grass.DeadZoneNormal);
		const float dead = saturate(depth / max(Grass.DeadZoneFade, 1.0f));
		soil = lerp(soil, Grass.DeadColor * 0.5f, dead);
		grass = lerp(grass, Grass.DeadColor * lerp(0.6f, 1.0f, kAverageBladeHeight), dead);
		const float pixel = max(fwidth(depth), 0.001f);
		glow = float3(2.5f, 0.12f, 0.05f) * (1.0f - smoothstep(0.0f, 30.0f + pixel, abs(depth)));
	}

	// Soil: flat ground, sun (Lambert) plus sky. Shadows (players, stands, the grass) take away the sun.
	const float3 normal = float3(0.0f, 0.0f, 1.0f);
	const float sunShadow = GetSunShadow(input.WorldPosition, normal, GetGrassShadowBias(input.WorldPosition));
	const float sun = saturate(dot(normal, Frame.SunDirection)) * sunShadow;
	const float3 soilRadiance = soil * (Frame.SunColor * sun + GetAmbientLight(normal));

	// Grass: the far blades' own averaged shading. It takes over exactly where the blades switch to it
	// (GetGrassDetail falls from 1 to 0 as a blade shrinks from 14 to 2 pixels tall), so the gaps between
	// blades and the blades themselves show the same colour. Off the field there is no grass.
	const float grassLook = onField ? 1.0f - GetGrassDetail(Grass.BladeHeight, distance(Frame.CameraPosition, input.WorldPosition)) : 0.0f;
	const float3 grassRadiance = ShadeGrassAverage(grass, input.WorldPosition, sunShadow);

	float3 radiance = lerp(soilRadiance, grassRadiance, grassLook) + glow;
	if (Frame.DebugMode == DEBUG_MODE_CASCADES)
	{
		radiance *= GetShadowCascadeTint(input.WorldPosition);
	}
	return float4(ToneMap(radiance), 1.0f);
}
