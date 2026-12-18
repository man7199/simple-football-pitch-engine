#pragma once

#include "core/JsonFwd.h"
#include "scene/Component.h"

#include <DirectXMath.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ge
{
	class Mesh;
	class SkinnedMesh;

	/** One mesh of a MeshRenderer, placed relative to the object. */
	struct MeshPart
	{
		std::string Name;									// for the inspector and for components that recolour parts ("Shirt")
		const Mesh* Geometry = nullptr;						// owned by the MeshLibrary
		DirectX::XMFLOAT3 Offset = { 0.f, 0.f, 0.f };		// cm, in the object's space (before its rotation and scale)
		DirectX::XMFLOAT3 Scale = { 1.f, 1.f, 1.f };
		DirectX::XMFLOAT3 Rotation = { 0.f, 0.f, 0.f };	// degrees about the object's X, then Y, then Z (a limb's swing)
		DirectX::XMFLOAT3 Color = { 0.6f, 0.6f, 0.6f };	// linear
		uint32_t Material = 0;								// OBJECT_MATERIAL_* in shaders/ObjectShared.h
		float Gloss = 0.2f;									// 0 = cloth, 1 = polished
		bool Hidden = false;								// not drawn (a skinned mesh stands in for it); not saved
	};

	/**
	 * A skinned mesh drawn with the parts (a game sets it every frame; not saved). Bones take the
	 * mesh from its bind pose to the object's space; Colors fill the mesh's colour slots.
	 */
	struct SkinnedPart
	{
		static constexpr int kMaxBones = 16;		// SKIN_MAX_BONES
		static constexpr int kRegionCount = 8;		// SKIN_REGION_COUNT

		const SkinnedMesh* Geometry = nullptr;		// owned by the game
		DirectX::XMFLOAT4X4 Bones[kMaxBones] = {};
		DirectX::XMFLOAT3 Colors[kRegionCount] = {};
		float Gloss = 0.2f;
	};

	/**
	 * Which group of the sun's shadow casters an object is in (ShadowSettings switches each group on
	 * and off). Scenery is big and still (the stands), objects are what moves (players, the ball).
	 */
	enum class ShadowCaster : uint32_t
	{
		None,
		Object,
		Scenery,
	};

	/**
	 * Makes a game object visible: a list of mesh parts, drawn by ObjectPass. A simple player is a few
	 * capsules and spheres; the ball is one sphere with the football material.
	 */
	class MeshRenderer final : public Component
	{
	public:
		const char* GetTypeName() const override { return "Mesh Renderer"; }
		std::unique_ptr<Component> Clone() const override { return std::make_unique<MeshRenderer>(*this); }

		/** Parts are saved with the mesh's name in the MeshLibrary; a name not found on load leaves the part empty. */
		void Save(Json& out, const SerializationContext& context) const override;
		void Load(const Json& in, const SerializationContext& context) override;

		MeshPart* FindPart(const std::string& name)
		{
			for (MeshPart& part : Parts)
			{
				if (part.Name == name)
				{
					return &part;
				}
			}
			return nullptr;
		}
		const MeshPart* FindPart(const std::string& name) const
		{
			return const_cast<MeshRenderer*>(this)->FindPart(name);
		}

		/** The part's object -> world matrix, given the owner's world matrix. */
		static DirectX::XMMATRIX GetPartMatrix(const MeshPart& part, DirectX::FXMMATRIX objectWorld)
		{
			using namespace DirectX;
			return XMMatrixScaling(part.Scale.x, part.Scale.y, part.Scale.z)
				* XMMatrixRotationX(XMConvertToRadians(part.Rotation.x))
				* XMMatrixRotationY(XMConvertToRadians(part.Rotation.y))
				* XMMatrixRotationZ(XMConvertToRadians(part.Rotation.z))
				* XMMatrixTranslation(part.Offset.x, part.Offset.y, part.Offset.z)
				* objectWorld;
		}

		std::vector<MeshPart> Parts;
		SkinnedPart Skin;
		bool Visible = true;
		ShadowCaster Shadow = ShadowCaster::Object;
	};
}
