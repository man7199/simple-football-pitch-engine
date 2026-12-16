// Grass: turning a blade into vertices, and lighting it. Shared by the vertex shader path
// (GrassDraw.hlsl) and the mesh shader path (GrassMesh.hlsl).

#ifndef GRASS_BLADE_SHAPE_HLSLI
#define GRASS_BLADE_SHAPE_HLSLI

#include "grass/GrassCommon.hlsli"
#include "grass/GrassAverage.hlsli"
#include "Shadows.hlsli"

/** What the vertex (or mesh) shader hands to the pixel shader. */
struct GrassVertex
{
	float4 Position : SV_Position;
	float3 WorldPosition : POSITION0;
	float3 Normal : NORMAL0;			// rounded shading normal
	float3 Albedo : COLOR0;
	// x = across the blade -1..1, y = root 0 .. tip 1, z = detail: 1 = blade big on screen, full shading,
	// 0 = a few pixels tall, prefiltered (see GetBladeDetail). One attribute row, not two: the mesh shader
	// path outputs 256 vertices per group, and its output memory (32 KB) is nearly full.
	float3 BladeCoord : TEXCOORD0;
	float3 DebugColor : COLOR1;
};

/** How much detail a blade can show (GetGrassDetail in GrassAverage.hlsli). */
float GetBladeDetail(GrassBlade blade)
{
	return GetGrassDetail(blade.Height, distance(Frame.CameraPosition, blade.Position));
}

/** A point on the blade's centre line. */
struct BladePoint
{
	float3 Offset;		// from the root
	float3 Tangent;		// along the blade
	float HalfWidth;
};

/**
 * The blade's centre line is a cubic Bezier curve in the plane of its facing direction and up.
 * P0 is the root and P3 the tip; tilt decides how far the tip leans over, bend pushes the two middle
 * control points off the root-tip line. Wind makes the blade bob, more towards the tip.
 */
BladePoint EvaluateBlade(GrassBlade blade, float t)
{
	const float3 forward = float3(blade.Facing, 0.0f);
	const float3 up = float3(0.0f, 0.0f, 1.0f);

	// The bob is a wave travelling across the field with the wind, so neighbouring blades move together.
	// A small per-blade offset keeps it from looking mechanical.
	const float phase = dot(blade.Position.xy, Grass.WindDirection) * Grass.BobWaveNumber - Frame.Time * Grass.BobSpeed + blade.Hash * 1.5f;
	const float bob = blade.Wind * Grass.BobAmplitude;
	const float tilt = saturate(blade.Tilt + sin(phase) * bob);
	const float bend = blade.Bend * (1.0f + sin(phase + 1.7f) * bob * 2.0f);

	const float tiltAngle = tilt * (0.5f * PI);
	const float sinTilt = sin(tiltAngle);
	const float cosTilt = cos(tiltAngle);

	const float3 chordDirection = forward * sinTilt + up * cosTilt;
	const float3 chordNormal = up * sinTilt - forward * cosTilt;

	const float3 p3 = chordDirection * blade.Height;
	const float3 p1 = p3 * 0.33f + chordNormal * (bend * blade.Height * 0.6f);
	const float3 p2 = p3 * 0.66f + chordNormal * (bend * blade.Height);

	const float s = 1.0f - t;

	BladePoint result;
	result.Offset = p1 * (3.0f * s * s * t) + p2 * (3.0f * s * t * t) + p3 * (t * t * t);

	const float3 derivative = p1 * (3.0f * s * s) + (p2 - p1) * (6.0f * s * t) + (p3 - p2) * (3.0f * t * t);
	const float derivativeLength = length(derivative);
	result.Tangent = (derivativeLength > 0.0001f) ? (derivative / derivativeLength) : up;

	// Slight taper; the tip itself is a single vertex.
	result.HalfWidth = 0.5f * blade.Width * (1.0f - 0.7f * t * t);
	return result;
}

/** Colour for the LOD debug view: LOD 0 red, 1 orange, 2 yellow, 3 green, 4 cyan, 5 blue, 6 purple, 7 pink. */
float3 LodDebugColor(float continuousLod)
{
	const float3 colors[8] = {
		float3(1.0, 0.15, 0.1), float3(1.0, 0.5, 0.1), float3(1.0, 0.9, 0.1), float3(0.2, 0.9, 0.2),
		float3(0.1, 0.8, 0.9), float3(0.2, 0.3, 1.0), float3(0.6, 0.2, 0.9), float3(1.0, 0.4, 0.8) };
	const uint lastLod = Grass.NumLods - 1;
	const uint lower = min((uint)continuousLod, lastLod);
	const uint upper = min(lower + 1, lastLod);
	return lerp(colors[lower], colors[upper], (lower == lastLod) ? 0.0f : frac(continuousLod));
}

/**
 * Vertex vertexIndex of a blade with the given number of segments. Vertices come in left/right pairs
 * going up the blade, then one tip vertex: in that order they form a triangle strip.
 */
GrassVertex BuildGrassVertex(GrassBlade blade, uint vertexIndex, uint segments)
{
	const bool isTip = vertexIndex >= segments * 2u;
	const float t = isTip ? 1.0f : (float)(vertexIndex >> 1u) / (float)segments;
	const float sideSign = isTip ? 0.0f : (((vertexIndex & 1u) != 0) ? 1.0f : -1.0f);

	const BladePoint bladePoint = EvaluateBlade(blade, t);

	const float3 side = float3(-blade.Facing.y, blade.Facing.x, 0.0f);
	const float3 faceNormal = normalize(cross(bladePoint.Tangent, side));
	// Tilt the normal outwards at the two edges, so the flat blade shades as if it were rounded.
	const float3 normal = normalize(faceNormal + side * (sideSign * Grass.NormalRounding));

	float3 worldPosition = blade.Position + bladePoint.Offset + side * (sideSign * bladePoint.HalfWidth);

	// --- View-space thickening ---
	// A blade seen edge-on is thinner than a pixel and shimmers. Push its two edges apart along the
	// screen's right vector the more it turns edge-on. Looking along the blade (straight down at upright
	// grass) there is no thin edge to fix, so it fades out there.
	const float3 toCamera = normalize(Frame.CameraPosition - worldPosition);
	const float viewDotNormal = abs(dot(toCamera, faceNormal));
	const float edgeOn = 1.0f - viewDotNormal;
	const float alongView = dot(toCamera, bladePoint.Tangent);
	const float sideView = saturate(1.0f - alongView * alongView * 2.0f);
	const float thicken = edgeOn * edgeOn * edgeOn * edgeOn * smoothstep(0.0f, 0.2f, viewDotNormal) * sideView * Grass.ViewThickening;
	const float screenSide = (dot(side, Frame.CameraRight) < 0.0f) ? -1.0f : 1.0f;
	worldPosition += Frame.CameraRight * (screenSide * sideSign * bladePoint.HalfWidth * thicken);

	// --- Colour ---
	// Far away, every point of the blade takes the blade's average colour (see GetBladeDetail).
	const float detail = GetBladeDetail(blade);
	const float shadeT = lerp(kAverageBladeHeight, t, detail);

	const float brightness = (float)(blade.Packed & 0xffu) * (2.0f / 255.0f);
	const bool painted = ((blade.Packed >> 9u) & 1u) != 0;
	float3 albedo = lerp(Grass.RootColor, Grass.TipColor, shadeT) * brightness;
	if (painted)
	{
		albedo = lerp(kPaintRootColor, kPaintTipColor, shadeT);
	}

	// Worn grass (memory) pales from the tips down; dead grass (behind the ENDLESS zone) goes ash-brown.
	const float wear = (float)((blade.Packed >> 10u) & 0xffu) * (1.0f / 255.0f);
	const float dead = (float)((blade.Packed >> 18u) & 0xffu) * (1.0f / 255.0f);
	albedo = lerp(albedo, Grass.WornColor, saturate(wear * 1.6f - (1.0f - shadeT) * 0.6f));
	albedo = lerp(albedo, Grass.DeadColor * lerp(0.6f, 1.0f, shadeT), dead);

	GrassVertex output;
	output.Position = mul(float4(worldPosition, 1.0f), Frame.ViewProjection);
	output.WorldPosition = worldPosition;
	output.Normal = normal;
	output.Albedo = albedo;
	output.BladeCoord = float3(sideSign, t, detail);

	output.DebugColor = float3(0.0f, 0.0f, 0.0f);
	if (Frame.DebugMode == DEBUG_MODE_LOD)
	{
		output.DebugColor = LodDebugColor(GetContinuousLod(distance(blade.Position, Frame.CullCameraPosition)));
	}
	else if (Frame.DebugMode == DEBUG_MODE_TILES)
	{
		const int2 tile = int2(floor((blade.Position.xy - Grass.GridMin) / Grass.TileSize)) + Grass.GridTileOffset;
		output.DebugColor = DebugColor((uint)tile.x + (uint)tile.y * 1024u);
	}
	return output;
}

/**
 * Lighting for a grass blade. Unreal's material system did this before; here it is written out:
 *   - wrapped diffuse: a thin blade scatters light, so it does not go black right at the terminator
 *   - transmission: with the sun behind the blade, light shines through it (the glow of backlit grass)
 *   - specular: the waxy surface gives a soft highlight
 *   - root darkening: dense grass shadows its own lower part
 *   - sky / ground ambient
 */
float4 ShadeGrass(GrassVertex input, bool isFrontFace)
{
	if (Frame.DebugMode == DEBUG_MODE_LOD || Frame.DebugMode == DEBUG_MODE_TILES)
	{
		return float4(input.DebugColor, 1.0f);
	}

	// Both sides of a blade are drawn; the back side gets the flipped normal.
	float3 normal = normalize(input.Normal);
	normal = isFrontFace ? normal : -normal;

	if (Frame.DebugMode == DEBUG_MODE_NORMALS)
	{
		return float4(normal * 0.5f + 0.5f, 1.0f);
	}

	const float3 toCamera = normalize(Frame.CameraPosition - input.WorldPosition);
	const float3 toSun = Frame.SunDirection;
	const float3 albedo = input.Albedo;
	const float lookingIntoSun = pow(saturate(dot(-toCamera, toSun)), 4.0f);

	// Sun shadow (players, stands, other blades). Close up the blade's own normal decides which side the
	// lookup moves to; far away (prefiltered) the field's, straight up.
	const float3 up = float3(0.0f, 0.0f, 1.0f);
	float3 shadowNormal = lerp(up, normal, input.BladeCoord.z);
	shadowNormal = (dot(shadowNormal, shadowNormal) > 0.0001f) ? normalize(shadowNormal) : up;
	const float sunShadow = GetSunShadow(input.WorldPosition, shadowNormal, GetGrassShadowBias(input.WorldPosition));

	// ---- Full detail: this point of this blade ----
	const float normalDotSun = dot(normal, toSun);
	const float diffuse = saturate((normalDotSun + 0.3f) / 1.3f);
	const float transmission = Grass.Translucency * saturate(-normalDotSun) * (0.35f + lookingIntoSun);
	const float3 halfVector = normalize(toSun + toCamera);
	const float specular = pow(saturate(dot(normal, halfVector)), Grass.Glossiness) * Grass.SpecularStrength * saturate(normalDotSun);
	const float occlusion = lerp(1.0f - Grass.RootDarkening, 1.0f, smoothstep(0.0f, 0.8f, input.BladeCoord.y));

	float3 detailed = albedo * Frame.SunColor * ((diffuse + transmission) * sunShadow);
	detailed += albedo * GetAmbientLight(normal);
	detailed *= occlusion;
	detailed += Frame.SunColor * (specular * occlusion * sunShadow);

	// ---- Prefiltered: the average over a whole blade (GrassAverage.hlsli; the far ground uses it too) ----
	const float3 prefiltered = ShadeGrassAverage(albedo, input.WorldPosition, sunShadow);

	float3 radiance = lerp(prefiltered, detailed, input.BladeCoord.z);
	if (Frame.DebugMode == DEBUG_MODE_CASCADES)
	{
		radiance *= GetShadowCascadeTint(input.WorldPosition);
	}
	return float4(ToneMap(radiance), 1.0f);
}

#endif // GRASS_BLADE_SHAPE_HLSLI
