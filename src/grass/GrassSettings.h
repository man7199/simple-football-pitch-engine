#pragma once

#include "gpu/ShaderTypes.h"
#include "grass/GrassShared.h"

#include <cstdint>

namespace ge
{
	// The C++ and HLSL layouts must match byte for byte (see the note in ShaderShared.h).
	static_assert(sizeof(shader::GrassBlade) == 48, "GrassBlade must be 48 bytes, as in HLSL");
	static_assert(sizeof(shader::GrassConstants) == 22 * 16, "GrassConstants layout changed: check the HLSL packing");
	static_assert(sizeof(shader::GrassStamp) == 48, "GrassStamp must be 48 bytes, as in HLSL");
	static_assert(sizeof(shader::GrassMemoryConstants) == 48, "GrassMemoryConstants layout changed: check the HLSL packing");
	static_assert(sizeof(shader::GrassPassConstants) == 16, "GrassPassConstants must be 4 root constants");

	/**
	 * Everything that decides how the grass field looks. Defaults: a 105 x 68 m football pitch,
	 * about 8,400 blades per square metre close to the camera.
	 *
	 * Starts from the UE5 plugin's values, with the look changes made there afterwards: less colour
	 * variation per clump and no shared clump facing (both made the pitch blotchy), and gentler wind.
	 */
	class JsonValue;

	struct GrassSettings
	{
		// ---- Layout ----
		float FieldSizeX = 10500.f;			// cm, along X (the length of the pitch)
		float FieldSizeY = 6800.f;
		float TileSize = 280.f;				// cm; tiles are culled and given a LOD on the GPU
		uint32_t BladesPerTileSide = 256;	// at LOD 0; power of two

		// ---- LOD ----
		uint32_t NumLods = 5;				// 1 .. GRASS_MAX_LODS (8), live; each LOD keeps a quarter of the blades of the one before
		float Lod0Distance = 400.f;			// cm; every blade is drawn up to here, each LOD doubles it
		float MaxDrawDistance = 9000.f;		// cm; blades fade out towards it, the ground takes over
		float WidthLodScale = 0.8f;			// how much blades widen per LOD to keep the coverage
		float NearDetailLod = 1.f;			// blades below this continuous LOD get the 15-vertex shape
		// Starting capacities of the blade buffers (compute path). GrassRenderer grows them when the GPU
		// reports more blades than fit, e.g. after raising Lod0Distance (the blade count grows with its square).
		uint32_t MaxBladesNear = 900000;
		uint32_t MaxBladesFar = 1400000;

		// ---- Blade shape ----
		float BladeHeight = 3.5f;			// cm (a match pitch is cut to about 25-30 mm)
		float HeightVariation = 0.15f;
		float BladeWidth = 1.3f;			// cm at the root
		float Tilt = 0.3f;					// 0 = upright, 1 = flat
		float TiltVariation = 0.12f;
		float Bend = 0.25f;
		float NormalRounding = 0.35f;
		float ViewThickening = 1.f;

		// ---- Clumps ----
		float ClumpSize = 30.f;
		float ClumpPull = 0.04f;
		float ClumpHeightVariation = 0.02f;
		float ClumpFacing = 0.f;

		// ---- Mowing stripes and colour ----
		float StripeWidth = 550.f;
		float MowStrength = 0.15f;
		float StripeContrast = 0.25f;
		float ColorVariation = 0.05f;
		float LineHalfWidth = 6.f;			// painted lines are 12 cm wide

		// ---- Wind ----
		float WindDirectionX = 1.f;
		float WindDirectionY = 0.3f;
		float WindStrength = 0.08f;
		float WindSpeed = 300.f;			// cm/s the gusts travel
		float WindNoiseScale = 0.003f;		// 1 / gust size
		float BobAmplitude = 0.15f;
		float BobSpeed = 4.f;

		// ---- Lighting (linear colours) ----
		float RootColor[3] = { 0.020f, 0.065f, 0.012f };
		float TipColor[3] = { 0.090f, 0.250f, 0.040f };
		float GroundColor[3] = { 0.050f, 0.150f, 0.026f };
		float RootDarkening = 0.6f;
		float Translucency = 0.6f;
		float SpecularStrength = 0.15f;
		float Glossiness = 24.f;
		// Far sun lighting: grass seen at a low angle glows when you look towards the sun, and brightens
		// around the point opposite the sun. Smooth over the whole far field, so it gives it light and
		// shade without anything that could shimmer. Only the far, averaged grass (and the far ground).
		bool FarSunLighting = true;
		float SheenStrength = 0.5f;
		float HotspotStrength = 1.0f;

		// ---- Endless field ----
		// Off: the grass covers the pitch (FieldSizeX x FieldSizeY). On: the tile grid follows the camera
		// and the field never ends (no painted lines). ENDLESS mode turns it on by itself while it runs;
		// this switch is for looking at it in the editor.
		bool Endless = false;
		float EndlessRadius = 12000.f;		// cm around the camera the grid covers; layout (sizes the tile lists)

		// ---- Memory: footprints, ball tracks, wear (a ring-buffer texture around the player) ----
		bool MemoryEnabled = true;
		uint32_t MemoryResolution = 2048;	// texels per side; layout (sizes the texture at start-up)
		float MemoryTexelSize = 5.f;		// cm; 2048 x 5 cm = a 102 m window
		float PressRecoveryTime = 3.f;		// s for pressed grass to stand up again (to 37%)
		float WearPerMetre = 0.4f;			// wear added by a ball rolling one metre over the same grass
		float FootprintWear = 0.03f;		// wear added by one footprint
		float WornHeightScale = 0.55f;		// a fully worn blade keeps this much of its height
		float PressTilt = 0.96f;			// how flat fully pressed blades lie
		float WornColor[3] = { 0.16f, 0.13f, 0.05f };
		float DeadColor[3] = { 0.07f, 0.055f, 0.04f };	// grass behind the ENDLESS dead zone
		float DeadZoneFade = 200.f;			// cm over which it dies

		/** The memory window's side, cm. */
		float GetMemoryWorldSize() const { return (float)MemoryResolution * MemoryTexelSize; }
		/** Tiles per side of the endless grid. */
		uint32_t GetEndlessTiles() const;

		/** Tallest a blade can be, for the tiles' bounding boxes. */
		float GetMaxBladeHeight() const
		{
			return BladeHeight * (1.f + HeightVariation) * (1.f + ClumpHeightVariation) + 1.f;
		}

		/**
		 * Writes / reads every setting (engine settings file). Missing keys keep their current value.
		 * The layout fields only take effect when read before GrassRenderer::Initialize (they size the buffers).
		 */
		void Save(JsonValue& out) const;
		void Load(const JsonValue& in);

		/**
		 * How many LODs can be used: at most GRASS_MAX_LODS, and each LOD halves the blades per tile side,
		 * so the last one must still have one blade per side (256 per side allows 9; GRASS_MAX_LODS is 8).
		 */
		uint32_t GetMaxLodCount() const;

		/** NumLods clamped to 1 .. GetMaxLodCount(). */
		uint32_t GetLodCount() const;

		uint32_t GetTilesX() const;
		uint32_t GetTilesY() const;

		/**
		 * Fills the constant buffer. cullMargin turns a size in cm into a clip-space margin for the
		 * per-blade frustum test (see GrassRenderer::UploadConstants).
		 */
		void ToConstants(shader::GrassConstants& out, float cullMargin) const;
	};
}
