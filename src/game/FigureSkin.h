#pragma once

#include "game/Figure.h"
#include "render/SkinnedMeshData.h"

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <vector>

namespace ge
{
	struct ImportedModel;
	class SkinnedMesh;

	namespace figure
	{
		/** A player model's colour slots (SkinnedVertex::Region): filled from the kit the bot paints on the parts. */
		enum SkinRegion : uint32_t
		{
			kRegionSkin, kRegionShirt, kRegionSleeve, kRegionShorts, kRegionSocks, kRegionBoots, kRegionHair, kRegionEyes
		};
	}

	struct FigureSkinOptions
	{
		float Height = 0.f;			// cm, feet to the top of the head; 0 keeps the model's own size
		float Turn = 0.f;			// degrees about up, for a model that does not face glTF's front (+Z)
		DirectX::XMFLOAT3 HairColor = { 0.05f, 0.035f, 0.025f };
	};

	/**
	 * An imported model fitted to the code-built figure, so the figure's poses bend it.
	 *
	 * Each of the model's joints is matched by name to one of the figure's parts (thigh, shin, ...;
	 * MatchJointName), and its vertices are re-weighted to those parts. The figure takes the model's
	 * measurements (hip height, limb lengths), so its joints sit where the model's are. Each part
	 * gets a bind matrix: the part's frame as it would be with the model standing as it does in the
	 * file (its limbs pointing wherever the file has them, a T-pose or an A-pose). Every frame a
	 * part's bone is then inverse(bind) * the part's frame now, and the GPU blends up to four per vertex.
	 *
	 * No animation clips: the run, the crouch, the lunge, the head turn are the figure's, as before.
	 * Colours come from the kit (regions by body part: shirt, sleeves, shorts, socks, boots), not
	 * from the model's textures.
	 */
	struct FigureSkin
	{
		SkinnedMeshData Mesh;										// the bind pose in the figure's space (feet at z = 0, facing +X)
		figure::Proportions Body;									// the model's measurements
		DirectX::XMFLOAT4X4 InverseBind[figure::kPartCount] = {};	// bind pose -> each part's own space
		DirectX::XMFLOAT3 HairColor = {};
		std::vector<std::string> Report;							// how the joints were matched (the inspector)
		const SkinnedMesh* Gpu = nullptr;							// set by whoever uploads Mesh
	};

	/**
	 * Fits the model (and optional hair, a separate file made for the same body: it follows the head)
	 * to the figure. False with error set when it cannot (a limb not found: the report says which).
	 */
	bool BuildFigureSkin(const ImportedModel& body, const ImportedModel* hair, const FigureSkinOptions& options, FigureSkin& out, std::string& error);

	/** Each part's bone for these frames (bones has room for SkinnedPart::kMaxBones; the rest are identity). */
	void ComputeSkinMatrices(const FigureSkin& skin, const figure::PartFrame frames[figure::kPartCount], DirectX::XMFLOAT4X4* bones);

	/** A bone that shrinks what it carries to a point at its joint (the head, hidden from inside it). */
	void CollapseSkinBone(const FigureSkin& skin, const figure::PartFrame& frame, int part, DirectX::XMFLOAT4X4& bone);

	/**
	 * The figure part a joint name stands for (figure::PartIndex), or -1 when the name says nothing
	 * (it then follows its parent). Knows the common rigs' names: Mixamo (LeftUpLeg), Unreal
	 * (thigh_l), Blender (Thigh.L), Unity humanoid (LeftUpperLeg). sideHint: the joint's Y (+ is the
	 * right) for a limb whose name does not say which side.
	 */
	int MatchJointName(const std::string& name, float sideHint);
}
