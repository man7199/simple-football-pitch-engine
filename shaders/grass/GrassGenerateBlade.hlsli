// Grass: building one blade. Shared by the compute path (GenerateBladesCS) and the mesh shader path
// (GrassAS), so both draw exactly the same field.

#ifndef GRASS_GENERATE_BLADE_HLSLI
#define GRASS_GENERATE_BLADE_HLSLI

#include "grass/GrassCommon.hlsli"
#include "PitchMarkings.hlsli"
#include "MowingStripes.hlsli"

// The grass memory (footprints, tracks, wear; see GrassMemory.hlsl), through the compute root
// signature's descriptor table. The sampler WRAPs, which turns world position / window size into the
// ring buffer's "world texel mod resolution".
Texture2D<float4> GrassMemory : register(t0);
SamplerState MemorySampler : register(s0);

/**
 * Builds blade number localIndex of a tile at a LOD. Returns false when there is no blade: outside the
 * field, faded out by LOD, or outside the view.
 *
 * Every blade is identified by its cell on the LOD 0 grid. A LOD k tile only visits every 2^k-th cell,
 * so the blades it creates are exactly the blades a LOD 0 tile would create there, with the same random
 * values. Changing LOD therefore never moves a blade: blades only appear or disappear.
 */
bool GenerateBlade(uint lod, uint2 tile, uint localIndex, out GrassBlade blade, out float continuousLod)
{
	blade = (GrassBlade)0;
	continuousLod = 0.0f;

	const uint bladesPerSide = max(Grass.BladesPerSideLod0 >> lod, 1u);
	if (localIndex >= bladesPerSide * bladesPerSide)
	{
		return false;
	}

	const uint2 cell0 = uint2(localIndex % bladesPerSide, localIndex / bladesPerSide) << lod;
	// Seeded by the tile's place in the world, not in the grid: when the grid follows the camera
	// (endless field) the same ground still grows the same blades. Negative tiles wrap around as uints,
	// which is fine for a hash.
	const uint2 worldTile = uint2(int2(tile) + Grass.GridTileOffset);
	const uint2 globalCell = worldTile * Grass.BladesPerSideLod0 + cell0;
	const uint seed = Hash2D(globalCell);

	// The highest LOD this blade still exists in: the number of trailing zero bits of its cell.
	const uint maxLod = Grass.NumLods - 1;
	const uint lowBits = cell0.x | cell0.y;
	const uint surviveLevel = (lowBits == 0) ? maxLod : min(firstbitlow(lowBits), maxLod);

	// Jitter over the whole area the blade is responsible for at its last LOD, so sparse LODs do not
	// look like a grid.
	const float cellSize0 = Grass.TileSize / (float)Grass.BladesPerSideLod0;
	const float2 tileMin = Grass.GridMin + float2(tile) * Grass.TileSize;
	const float2 jitter = float2(Rand(seed, 0), Rand(seed, 1)) * (float)(1u << surviveLevel);
	float3 position = float3(tileMin + (float2(cell0) + jitter) * cellSize0, 0.0f);

	// --- Clumps: pull the blade a little towards its clump's centre ---
	float2 clumpCenter;
	uint clumpSeed;
	FindClump(position.xy, Grass.ClumpSize, clumpCenter, clumpSeed);
	position.xy = lerp(position.xy, clumpCenter, Grass.ClumpPull * Rand(seed, 2));

	if (Grass.Endless == 0 && (any(position.xy < Grass.FieldMin) || any(position.xy > Grass.FieldMax)))
	{
		return false;
	}
	// ENDLESS between stands: the tiles along the stands' fronts reach under them; not those blades.
	if (HasCorridor() && abs(dot(position.xy, GetCorridorSide()) - Grass.CorridorCentre) > Grass.CorridorHalfWidth)
	{
		return false;
	}

	// --- Continuous LOD ---
	const float distanceToCamera = distance(position, Frame.CullCameraPosition);
	continuousLod = GetContinuousLod(distanceToCamera);

	// A blade that does not exist in the next LOD shrinks away over the second half of its last level,
	// so LOD changes never pop. All blades fade out before the maximum distance.
	float keep = (surviveLevel < maxLod) ? saturate(((float)surviveLevel + 1.0f - continuousLod) * 2.0f) : 1.0f;
	keep *= 1.0f - smoothstep(Grass.MaxDrawDistance * 0.8f, Grass.MaxDrawDistance, GetLodDistance(distanceToCamera));
	if (keep <= 0.02f)
	{
		return false;
	}

	// --- Shape ---
	const float clumpRandA = Rand(clumpSeed, 2);
	const float clumpRandB = Rand(clumpSeed, 3);

	float height = Grass.BladeHeight * (1.0f + (Rand(seed, 3) * 2.0f - 1.0f) * Grass.HeightVariation);
	height *= 1.0f + (clumpRandA * 2.0f - 1.0f) * Grass.ClumpHeightVariation;

	// Fewer blades far away, so the remaining ones get wider to keep the field covered.
	float width = Grass.BladeWidth * lerp(0.75f, 1.25f, Rand(seed, 4));
	width *= exp2(min(continuousLod, (float)maxLod) * Grass.WidthLodScale);

	height *= keep;
	width *= keep;

	float tilt = Grass.BaseTilt + (Rand(seed, 5) * 2.0f - 1.0f) * Grass.TiltVariation;
	float bend = Grass.BaseBend * lerp(0.5f, 1.5f, Rand(seed, 6));

	// Facing: random, pulled towards a direction shared by the clump.
	const float angle = Rand(seed, 7) * 2.0f * PI;
	float2 facing = float2(cos(angle), sin(angle));
	const float clumpAngle = clumpRandB * 2.0f * PI;
	facing += float2(cos(clumpAngle), sin(clumpAngle)) * Grass.ClumpFacing * 2.0f;

	// --- Mowing stripes ---
	// Bands across the length of the pitch, each a little lighter or darker. Only brightness changes, so
	// a stripe looks the same from every direction (as on TV). MowStrength combs the whole pitch one way.
	// (int, not uint: on the endless field the stripes carry on below FieldMin.x.)
	const int stripeIndex = (int)floor((position.x - Grass.FieldMin.x) / max(Grass.StripeWidth, 1.0f));
	const uint stripeParity = (uint)stripeIndex & 1u;
	// The brightness is averaged over what a pixel covers there, exactly as on the ground: far away a band
	// is thinner than a pixel, and the blades' hard stripes made moire that slid across the far field.
	const float stripeFootprint = GetGroundFootprintX(Frame.CameraPosition, position, Frame.PixelsPerCm);
	const float stripe = GetFilteredStripe(position.x - Grass.FieldMin.x, Grass.StripeWidth, stripeFootprint);
	facing += float2(0.0f, 1.0f) * Grass.MowStrength * 4.0f;
	tilt += Grass.MowStrength * 0.25f;

	// --- Wind ---
	const float wind = GetWindNoise(position.xy, Frame.Time) * Grass.WindStrength;
	facing += Grass.WindDirection * wind * 1.5f;
	tilt += wind * 0.25f;

	const float facingLength = length(facing);
	facing = (facingLength > 0.0001f) ? (facing / facingLength) : float2(1.0f, 0.0f);

	// --- Memory: pressed and worn grass ---
	// Footprints and the ball's track lay the blades down towards where the foot or ball was going;
	// they stand up again over a few seconds. Wear (grass walked on a lot) is permanent: shorter, paler.
	float press = 0.0f;
	float wear = 0.0f;
	if (Grass.MemoryEnabled != 0 && all(position.xy > Grass.MemoryWindowMin) && all(position.xy < Grass.MemoryWindowMax))
	{
		const float4 memory = GrassMemory.SampleLevel(MemorySampler, position.xy * Grass.MemoryInvWorldSize, 0.0f);
		press = saturate(memory.r * lerp(0.75f, 1.25f, Rand(seed, 10)));
		wear = saturate(memory.a);
		if (press > 0.01f)
		{
			float2 lie = memory.gb;
			const float lieLength = length(lie);
			lie = (lieLength > 0.01f) ? lie / lieLength : facing;
			// A little random turn per blade, so a footprint is not combed perfectly straight.
			const float wobble = (Rand(seed, 11) - 0.5f) * 0.8f;
			const float c = cos(wobble);
			const float s = sin(wobble);
			lie = float2(lie.x * c - lie.y * s, lie.x * s + lie.y * c);

			facing = normalize(lerp(facing, lie, press));
			tilt = lerp(tilt, Grass.PressTilt, press);
			bend *= 1.0f - press;
			position.z += 0.15f * press;	// lying blades just above the ground, not in it
		}
		height *= lerp(1.0f, Grass.WornHeightScale, wear);
		tilt += wear * 0.15f;
	}

	// --- Dead zone (ENDLESS): behind the line the grass withers and lies down ---
	float dead = 0.0f;
	if (Grass.DeadZoneEnabled != 0)
	{
		const float depth = Grass.DeadZoneDistance - dot(position.xy, Grass.DeadZoneNormal);
		dead = saturate(depth / max(Grass.DeadZoneFade, 1.0f));
		height *= lerp(1.0f, 0.45f, dead);
		tilt = lerp(tilt, 0.85f, dead);
	}

	tilt = clamp(tilt, 0.0f, 0.97f);

	// --- Frustum culling (per blade; the tile test was only a coarse one) ---
	const float4 clip = mul(float4(position + float3(0.0f, 0.0f, height * 0.5f), 1.0f), Frame.CullViewProjection);
	const float margin = (height + width) * Grass.CullMargin;
	if (clip.w < -margin || any(abs(clip.xy) > clip.w + margin))
	{
		return false;
	}

	// --- Colour ---
	float brightness = 1.0f;
	brightness += (clumpRandA - 0.5f) * Grass.ColorVariation;
	brightness += (Rand(seed, 8) - 0.5f) * Grass.ColorVariation * 0.5f;
	brightness += stripe * Grass.StripeContrast * 0.5f;
	const uint brightnessBits = (uint)round(saturate(brightness * 0.5f) * 255.0f);

	// Blades standing on a painted line are painted too.
	const bool painted = Grass.Endless == 0 && PitchLineDistance(position.xy, Grass.FieldMax) < Grass.LineHalfWidth;

	blade.Position = position;
	blade.Height = height;
	blade.Facing = facing;
	blade.Width = width;
	blade.Tilt = tilt;
	blade.Bend = bend;
	blade.Hash = Rand(seed, 9);
	blade.Wind = wind * (1.0f - 0.9f * press);	// pressed blades hardly move in the wind
	const uint wearBits = (uint)round(wear * 255.0f);
	const uint deadBits = (uint)round(dead * 255.0f);
	blade.Packed = brightnessBits | (stripeParity << 8) | ((painted ? 1u : 0u) << 9) | (wearBits << 10) | (deadBits << 18);
	return true;
}

#endif // GRASS_GENERATE_BLADE_HLSLI
