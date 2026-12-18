#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <vector>

namespace ge
{
	/**
	 * One corner of a skinned mesh: it follows up to four bones (shaders/Object.hlsl SkinnedVS), and
	 * takes its colour from one of the renderer's colour slots (Region), so a game can paint a
	 * team's kit onto a model without textures. Matches the skinned input layout in ObjectPass.
	 */
	struct SkinnedVertex
	{
		DirectX::XMFLOAT3 Position = {};	// cm, in the bind pose
		DirectX::XMFLOAT3 Normal = { 0.f, 0.f, 1.f };
		uint8_t Bones[4] = {};				// < SKIN_MAX_BONES
		uint8_t Weights[4] = {};			// 0..255, adding up to 255
		uint32_t Region = 0;				// < SKIN_REGION_COUNT
	};
	static_assert(sizeof(SkinnedVertex) == 36, "SkinnedVertex must match the input layout");

	struct SkinnedMeshData
	{
		std::vector<SkinnedVertex> Vertices;
		std::vector<uint32_t> Indices;		// clockwise seen from outside, like MeshData
	};
}
