#include "grass/GrassSettings.h"

#include "core/Json.h"

#include <algorithm>
#include <cmath>

namespace ge
{
	uint32_t GrassSettings::GetMaxLodCount() const
	{
		uint32_t count = 1;
		while (count < GRASS_MAX_LODS && (BladesPerTileSide >> count) >= 1u)
		{
			++count;
		}
		return count;
	}

	uint32_t GrassSettings::GetLodCount() const
	{
		return std::clamp(NumLods, 1u, GetMaxLodCount());
	}

	uint32_t GrassSettings::GetTilesX() const
	{
		return std::max(1u, (uint32_t)std::ceil(FieldSizeX / TileSize));
	}

	uint32_t GrassSettings::GetTilesY() const
	{
		return std::max(1u, (uint32_t)std::ceil(FieldSizeY / TileSize));
	}

	uint32_t GrassSettings::GetEndlessTiles() const
	{
		// One more than the radius needs, so the grid still covers it after snapping to whole tiles.
		return std::max(1u, (uint32_t)std::ceil(2.f * EndlessRadius / TileSize) + 1u);
	}

	void GrassSettings::ToConstants(shader::GrassConstants& out, float cullMargin) const
	{
		out = {};

		out.FieldMin = { -0.5f * FieldSizeX, -0.5f * FieldSizeY };
		out.FieldMax = { 0.5f * FieldSizeX, 0.5f * FieldSizeY };

		out.TileSize = TileSize;
		out.TilesX = GetTilesX();
		out.TilesY = GetTilesY();
		out.MaxTiles = out.TilesX * out.TilesY;

		out.BladesPerSideLod0 = BladesPerTileSide;
		out.NumLods = GetLodCount();
		out.Lod0Distance = Lod0Distance;
		out.MaxDrawDistance = MaxDrawDistance;

		out.WidthLodScale = WidthLodScale;
		out.NearDetailLod = NearDetailLod;
		out.MaxBladesNear = MaxBladesNear;	// GrassRenderer replaces these with the current buffer sizes
		out.MaxBladesFar = MaxBladesFar;

		out.CullMargin = cullMargin;
		out.MaxBladeHeight = GetMaxBladeHeight();
		out.LineHalfWidth = LineHalfWidth;
		out.LodDistanceScale = 1.f;	// GrassRenderer sets it from the camera's field of view

		out.BladeHeight = BladeHeight;
		out.HeightVariation = HeightVariation;
		out.BladeWidth = BladeWidth;
		out.BaseTilt = Tilt;

		out.TiltVariation = TiltVariation;
		out.BaseBend = Bend;
		out.NormalRounding = NormalRounding;
		out.ViewThickening = ViewThickening;

		out.ClumpSize = ClumpSize;
		out.ClumpPull = ClumpPull;
		out.ClumpHeightVariation = ClumpHeightVariation;
		out.ClumpFacing = ClumpFacing;

		out.StripeWidth = StripeWidth;
		out.MowStrength = MowStrength;
		out.StripeContrast = StripeContrast;
		out.ColorVariation = ColorVariation;

		// The wind direction must be a unit vector.
		const float windLength = std::sqrt(WindDirectionX * WindDirectionX + WindDirectionY * WindDirectionY);
		out.WindDirection = (windLength > 0.0001f) ? shader::float2{ WindDirectionX / windLength, WindDirectionY / windLength } : shader::float2{ 1.f, 0.f };
		out.WindStrength = WindStrength;
		out.WindSpeed = WindSpeed;

		out.WindNoiseScale = WindNoiseScale;
		out.BobAmplitude = BobAmplitude;
		out.BobSpeed = BobSpeed;
		// The bob wave travels at the wind speed: wave number = angular speed / travel speed.
		out.BobWaveNumber = BobSpeed / std::max(WindSpeed, 1.f);

		out.RootColor = { RootColor[0], RootColor[1], RootColor[2] };
		out.RootDarkening = RootDarkening;
		out.TipColor = { TipColor[0], TipColor[1], TipColor[2] };
		out.Translucency = Translucency;
		out.GroundColor = { GroundColor[0], GroundColor[1], GroundColor[2] };
		out.SpecularStrength = SpecularStrength;
		out.Glossiness = Glossiness;
		out.FarSunLighting = FarSunLighting ? 1u : 0u;
		out.SheenStrength = SheenStrength;
		out.HotspotStrength = HotspotStrength;

		// The grid as the fixed pitch; GrassRenderer moves it with the camera on the endless field and
		// fills in the memory window and the dead zone.
		out.Endless = 0;
		out.GridMin = out.FieldMin;
		out.GridTileOffset = { 0, 0 };
		out.DeadZoneNormal = { 1.f, 0.f };
		out.DeadZoneDistance = 0.f;
		out.DeadZoneEnabled = 0;
		out.DeadZoneFade = DeadZoneFade;
		out.MemoryEnabled = 0;
		out.MemoryInvWorldSize = 1.f / std::max(GetMemoryWorldSize(), 1.f);
		out.WornHeightScale = WornHeightScale;
		out.PressTilt = PressTilt;
		out.WornColor = { WornColor[0], WornColor[1], WornColor[2] };
		out.DeadColor = { DeadColor[0], DeadColor[1], DeadColor[2] };
	}
	void GrassSettings::Save(Json& out) const
	{
		out["fieldSizeX"] = FieldSizeX;
		out["fieldSizeY"] = FieldSizeY;
		out["tileSize"] = TileSize;
		out["bladesPerTileSide"] = BladesPerTileSide;
		out["numLods"] = NumLods;
		out["lod0Distance"] = Lod0Distance;
		out["maxDrawDistance"] = MaxDrawDistance;
		out["widthLodScale"] = WidthLodScale;
		out["nearDetailLod"] = NearDetailLod;
		out["maxBladesNear"] = MaxBladesNear;
		out["maxBladesFar"] = MaxBladesFar;
		out["bladeHeight"] = BladeHeight;
		out["heightVariation"] = HeightVariation;
		out["bladeWidth"] = BladeWidth;
		out["tilt"] = Tilt;
		out["tiltVariation"] = TiltVariation;
		out["bend"] = Bend;
		out["normalRounding"] = NormalRounding;
		out["viewThickening"] = ViewThickening;
		out["clumpSize"] = ClumpSize;
		out["clumpPull"] = ClumpPull;
		out["clumpHeightVariation"] = ClumpHeightVariation;
		out["clumpFacing"] = ClumpFacing;
		out["stripeWidth"] = StripeWidth;
		out["mowStrength"] = MowStrength;
		out["stripeContrast"] = StripeContrast;
		out["colorVariation"] = ColorVariation;
		out["lineHalfWidth"] = LineHalfWidth;
		out["windDirectionX"] = WindDirectionX;
		out["windDirectionY"] = WindDirectionY;
		out["windStrength"] = WindStrength;
		out["windSpeed"] = WindSpeed;
		out["windNoiseScale"] = WindNoiseScale;
		out["bobAmplitude"] = BobAmplitude;
		out["bobSpeed"] = BobSpeed;
		out["rootDarkening"] = RootDarkening;
		out["translucency"] = Translucency;
		out["specularStrength"] = SpecularStrength;
		out["glossiness"] = Glossiness;
		out["farSunLighting"] = FarSunLighting;
		out["sheenStrength"] = SheenStrength;
		out["hotspotStrength"] = HotspotStrength;
		out["rootColor"] = MakeVector(RootColor, 3);
		out["tipColor"] = MakeVector(TipColor, 3);
		out["groundColor"] = MakeVector(GroundColor, 3);
		out["endless"] = Endless;
		out["endlessRadius"] = EndlessRadius;
		out["memoryEnabled"] = MemoryEnabled;
		out["memoryResolution"] = MemoryResolution;
		out["memoryTexelSize"] = MemoryTexelSize;
		out["pressRecoveryTime"] = PressRecoveryTime;
		out["wearPerMetre"] = WearPerMetre;
		out["footprintWear"] = FootprintWear;
		out["wornHeightScale"] = WornHeightScale;
		out["pressTilt"] = PressTilt;
		out["wornColor"] = MakeVector(WornColor, 3);
		out["deadColor"] = MakeVector(DeadColor, 3);
		out["deadZoneFade"] = DeadZoneFade;
	}

	void GrassSettings::Load(const Json& in)
	{
		ReadField(in, "fieldSizeX", FieldSizeX);
		ReadField(in, "fieldSizeY", FieldSizeY);
		ReadField(in, "tileSize", TileSize);
		ReadField(in, "bladesPerTileSide", BladesPerTileSide);
		ReadField(in, "numLods", NumLods);
		ReadField(in, "lod0Distance", Lod0Distance);
		ReadField(in, "maxDrawDistance", MaxDrawDistance);
		ReadField(in, "widthLodScale", WidthLodScale);
		ReadField(in, "nearDetailLod", NearDetailLod);
		ReadField(in, "maxBladesNear", MaxBladesNear);
		ReadField(in, "maxBladesFar", MaxBladesFar);
		ReadField(in, "bladeHeight", BladeHeight);
		ReadField(in, "heightVariation", HeightVariation);
		ReadField(in, "bladeWidth", BladeWidth);
		ReadField(in, "tilt", Tilt);
		ReadField(in, "tiltVariation", TiltVariation);
		ReadField(in, "bend", Bend);
		ReadField(in, "normalRounding", NormalRounding);
		ReadField(in, "viewThickening", ViewThickening);
		ReadField(in, "clumpSize", ClumpSize);
		ReadField(in, "clumpPull", ClumpPull);
		ReadField(in, "clumpHeightVariation", ClumpHeightVariation);
		ReadField(in, "clumpFacing", ClumpFacing);
		ReadField(in, "stripeWidth", StripeWidth);
		ReadField(in, "mowStrength", MowStrength);
		ReadField(in, "stripeContrast", StripeContrast);
		ReadField(in, "colorVariation", ColorVariation);
		ReadField(in, "lineHalfWidth", LineHalfWidth);
		ReadField(in, "windDirectionX", WindDirectionX);
		ReadField(in, "windDirectionY", WindDirectionY);
		ReadField(in, "windStrength", WindStrength);
		ReadField(in, "windSpeed", WindSpeed);
		ReadField(in, "windNoiseScale", WindNoiseScale);
		ReadField(in, "bobAmplitude", BobAmplitude);
		ReadField(in, "bobSpeed", BobSpeed);
		ReadField(in, "rootDarkening", RootDarkening);
		ReadField(in, "translucency", Translucency);
		ReadField(in, "specularStrength", SpecularStrength);
		ReadField(in, "glossiness", Glossiness);
		ReadField(in, "farSunLighting", FarSunLighting);
		ReadField(in, "sheenStrength", SheenStrength);
		ReadField(in, "hotspotStrength", HotspotStrength);
		ReadVector(JsonGet(in, "rootColor"), RootColor, 3);
		ReadVector(JsonGet(in, "tipColor"), TipColor, 3);
		ReadVector(JsonGet(in, "groundColor"), GroundColor, 3);
		ReadField(in, "endless", Endless);
		ReadField(in, "endlessRadius", EndlessRadius);
		ReadField(in, "memoryEnabled", MemoryEnabled);
		ReadField(in, "memoryResolution", MemoryResolution);
		ReadField(in, "memoryTexelSize", MemoryTexelSize);
		ReadField(in, "pressRecoveryTime", PressRecoveryTime);
		ReadField(in, "wearPerMetre", WearPerMetre);
		ReadField(in, "footprintWear", FootprintWear);
		ReadField(in, "wornHeightScale", WornHeightScale);
		ReadField(in, "pressTilt", PressTilt);
		ReadVector(JsonGet(in, "wornColor"), WornColor, 3);
		ReadVector(JsonGet(in, "deadColor"), DeadColor, 3);
		ReadField(in, "deadZoneFade", DeadZoneFade);
	}
}
