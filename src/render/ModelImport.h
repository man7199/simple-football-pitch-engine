#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <vector>

namespace ge
{
	/**
	 * A model read from a glTF file (.gltf or .glb), on the CPU, ready for a game to turn into
	 * something it draws. Only shape and skeleton: no textures, no animation clips.
	 *
	 * Everything is converted to the engine's space: centimetres, Z up, X forward, Y to the right.
	 * glTF is metres, Y up, and its models face +Z with -X to their right, so (x, y, z) in the file
	 * becomes (z, -x, y) * 100 here. That swaps handedness, so the triangles are turned round too.
	 *
	 * Positions are the model as it stands in the file (its bind pose): skinned meshes put through
	 * their skin with the nodes as they are, other meshes placed by their node.
	 */
	struct ImportedVertex
	{
		DirectX::XMFLOAT3 Position = {};
		DirectX::XMFLOAT3 Normal = { 0.f, 0.f, 1.f };
		uint16_t Joints[4] = {};		// indices into ImportedModel::Joints
		float Weights[4] = {};			// add up to 1 (all 0: not attached to a joint)
		uint16_t Material = 0;			// index into ImportedModel::Materials
	};

	struct ImportedJoint
	{
		std::string Name;
		int Parent = -1;						// index into Joints, or -1
		DirectX::XMFLOAT3 Position = {};		// where it is in the bind pose (engine space)
		bool Weighted = false;					// some vertex hangs on it
	};

	struct ImportedModel
	{
		std::vector<ImportedVertex> Vertices;
		std::vector<uint32_t> Indices;			// triangles, clockwise seen from outside (this engine's winding)
		std::vector<ImportedJoint> Joints;		// every node of the file's skins, parents before children
		std::vector<std::string> Materials;		// names ("" when unnamed); [0] is always there
		DirectX::XMFLOAT3 BoundsMin = {};
		DirectX::XMFLOAT3 BoundsMax = {};

		uint32_t GetTriangleCount() const { return (uint32_t)(Indices.size() / 3); }
	};

	/** Reads the file. False with error set (a sentence for the inspector) if it cannot. */
	bool ImportModel(const std::string& path, ImportedModel& out, std::string& error);
}
