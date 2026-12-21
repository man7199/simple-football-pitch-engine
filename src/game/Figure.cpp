#include "game/Figure.h"

#include "game/FigureSkin.h"
#include "game/Prefabs.h"
#include "gpu/ShaderTypes.h"
#include "render/Mesh.h"
#include "render/MeshLibrary.h"
#include "render/MeshRenderer.h"

#include <DirectXMath.h>

using namespace DirectX;

// The figure on a MeshRenderer: its meshes, its parts, and the player model that can stand in for
// them. The poses and the joint chain are in FigurePose.cpp.
namespace ge::figure
{
	namespace
	{
		const Proportions kDefault;
		const float kThighLength = kDefault.ThighLength;
		const float kShinLength = kDefault.ShinLength;
		const float kUpperArmLength = kDefault.UpperArmLength;
		const float kForearmLength = kDefault.ForearmLength;
		const float kHeadRadius = kDefault.HeadRadius;

		const XMFLOAT3 kSkin = { 0.50f, 0.30f, 0.19f };
		const XMFLOAT3 kKitGrey = { 0.5f, 0.5f, 0.5f };	// painted over by BotComponent
		const XMFLOAT3 kBootColor = { 0.03f, 0.03f, 0.035f };

		const char* const kThigh[2] = { "ThighL", "ThighR" };
		const char* const kSock[2] = { "SockL", "SockR" };
		const char* const kBoot[2] = { "BootL", "BootR" };
		const char* const kSleeve[2] = { "SleeveL", "SleeveR" };
		const char* const kForearm[2] = { "ForearmL", "ForearmR" };

		/** The player model every figure wears (null: the parts). */
		const FigureSkin* g_Skin = nullptr;

		MeshPart Part(const char* name, const Mesh* mesh, const XMFLOAT3& scale, const XMFLOAT3& color, float gloss)
		{
			MeshPart part;
			part.Name = name;
			part.Geometry = mesh;
			part.Scale = scale;
			part.Color = color;
			part.Material = OBJECT_MATERIAL_PLAIN;
			part.Gloss = gloss;
			return part;
		}

		/** The colour of the part of that name (the bot paints the kit on the parts), or fallback. */
		XMFLOAT3 ColorOf(const MeshRenderer& renderer, const char* name, const XMFLOAT3& fallback)
		{
			const MeshPart* part = renderer.FindPart(name);
			return part != nullptr ? part->Color : fallback;
		}

		bool IsHeadPart(int index)
		{
			return index == kNeckPart || index == kHeadPart || index == kVisorPart;
		}

		/**
		 * Puts the skin on (hiding the parts it stands in for) or takes it off, bent to those frames.
		 * hideHead: the head parts hidden too, and the skin's head shrunk away.
		 */
		void WearSkin(MeshRenderer& renderer, const PartFrame frames[kPartCount], bool hideHead = false)
		{
			const bool wearing = g_Skin != nullptr && g_Skin->Gpu != nullptr;
			for (int i = 0; i < kPartCount; ++i)
			{
				if (MeshPart* part = renderer.FindPart(GetPartName(i)))
				{
					part->Hidden = wearing || (hideHead && IsHeadPart(i));
				}
			}
			if (!wearing)
			{
				renderer.Skin = SkinnedPart();
				return;
			}
			renderer.Skin.Geometry = g_Skin->Gpu;
			renderer.Skin.Gloss = 0.2f;
			ComputeSkinMatrices(*g_Skin, frames, renderer.Skin.Bones);
			if (hideHead)
			{
				// The head (with the hair, which follows it) and the visor: a point inside the head.
				CollapseSkinBone(*g_Skin, frames[kHeadPart], kHeadPart, renderer.Skin.Bones[kHeadPart]);
				CollapseSkinBone(*g_Skin, frames[kVisorPart], kVisorPart, renderer.Skin.Bones[kVisorPart]);
			}
			// The kit as the bot painted it on the parts.
			renderer.Skin.Colors[kRegionSkin] = ColorOf(renderer, "Head", kSkin);
			renderer.Skin.Colors[kRegionShirt] = ColorOf(renderer, prefab::kShirtPart, kKitGrey);
			renderer.Skin.Colors[kRegionSleeve] = ColorOf(renderer, kSleeve[0], kKitGrey);
			renderer.Skin.Colors[kRegionShorts] = ColorOf(renderer, prefab::kShortsPart, kKitGrey);
			renderer.Skin.Colors[kRegionSocks] = ColorOf(renderer, kSock[0], kKitGrey);
			renderer.Skin.Colors[kRegionBoots] = ColorOf(renderer, kBoot[0], kBootColor);
			renderer.Skin.Colors[kRegionHair] = g_Skin->HairColor;
			renderer.Skin.Colors[kRegionEyes] = { 0.02f, 0.02f, 0.025f };
		}
	}

	void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes)
	{
		// Each limb slightly longer than its bone, so the rounded ends overlap at the joints.
		meshes.Add(device, "FigThigh", MeshBuilder::Capsule(7.5f, kThighLength + 7.f, 14, 4));
		meshes.Add(device, "FigShin", MeshBuilder::Capsule(5.8f, kShinLength + 5.f, 12, 4));
		meshes.Add(device, "FigUpperArm", MeshBuilder::Capsule(5.f, kUpperArmLength + 6.f, 12, 4));
		meshes.Add(device, "FigForearm", MeshBuilder::Capsule(4.2f, kForearmLength + 4.f, 12, 4));
		meshes.Add(device, "FigTorso", MeshBuilder::Capsule(16.f, 56.f, 20, 6));
		meshes.Add(device, "FigPelvis", MeshBuilder::Capsule(13.f, 30.f, 16, 5));
		meshes.Add(device, "FigNeck", MeshBuilder::Capsule(5.f, 14.f, 10, 3));
	}

	void Build(MeshRenderer& renderer, const MeshLibrary& meshes)
	{
		const Mesh* box = meshes.Get(MeshLibrary::kBox);
		const Mesh* sphere = meshes.Get(MeshLibrary::kSphere);
		const XMFLOAT3 one = { 1.f, 1.f, 1.f };

		renderer.Parts.clear();
		// Body: chest flattened front to back and wider than deep, hips a little wider than they are deep.
		renderer.Parts.push_back(Part(prefab::kShirtPart, meshes.Get("FigTorso"), { 0.65f, 1.12f, 1.f }, kKitGrey, 0.15f));
		renderer.Parts.push_back(Part(prefab::kShortsPart, meshes.Get("FigPelvis"), { 0.8f, 1.15f, 1.f }, kKitGrey, 0.1f));
		renderer.Parts.push_back(Part("Neck", meshes.Get("FigNeck"), one, kSkin, 0.25f));
		renderer.Parts.push_back(Part("Head", sphere, { kHeadRadius, kHeadRadius * 0.95f, kHeadRadius * 1.08f }, kSkin, 0.25f));
		// A dark visor across the face shows which way the player is looking.
		renderer.Parts.push_back(Part("Visor", box, { 2.5f, 7.f, 1.8f }, { 0.02f, 0.02f, 0.025f }, 0.8f));
		for (int side = 0; side < 2; ++side)
		{
			renderer.Parts.push_back(Part(kSleeve[side], meshes.Get("FigUpperArm"), one, kKitGrey, 0.15f));
			renderer.Parts.push_back(Part(kForearm[side], meshes.Get("FigForearm"), one, kSkin, 0.25f));
			renderer.Parts.push_back(Part(kThigh[side], meshes.Get("FigThigh"), one, kSkin, 0.25f));
			renderer.Parts.push_back(Part(kSock[side], meshes.Get("FigShin"), one, kKitGrey, 0.1f));
			renderer.Parts.push_back(Part(kBoot[side], box, { 11.f, 4.5f, 4.f }, kBootColor, 0.6f));
		}
		Apply(renderer, Pose());
	}

	bool Has(const MeshRenderer& renderer)
	{
		for (const MeshPart& part : renderer.Parts)
		{
			if (part.Name == kThigh[0])
			{
				return true;
			}
		}
		return false;
	}

	void Apply(MeshRenderer& renderer, const Pose& pose)
	{
		Apply(renderer, pose, ViewOptions());
	}

	void Apply(MeshRenderer& renderer, const Pose& pose, const ViewOptions& options)
	{
		PartFrame frames[kPartCount];
		ComputeFrames(pose, GetProportions(), frames);
		for (int i = 0; i < kPartCount; ++i)
		{
			frames[i].Offset.x -= options.Back;	// the figure faces +X
			if (MeshPart* part = renderer.FindPart(GetPartName(i)))
			{
				part->Offset = frames[i].Offset;
				part->Rotation = frames[i].Rotation;
			}
		}
		WearSkin(renderer, frames, options.HideHead);
	}

	void SetSkin(const FigureSkin* skin)
	{
		g_Skin = skin;
	}

	const FigureSkin* GetSkin()
	{
		return g_Skin;
	}

	const Proportions& GetProportions()
	{
		return g_Skin != nullptr ? g_Skin->Body : kDefault;
	}

	void RefreshSkin(MeshRenderer& renderer)
	{
		PartFrame frames[kPartCount];
		ComputeFrames(Pose(), GetProportions(), frames);
		WearSkin(renderer, frames);
	}
}
