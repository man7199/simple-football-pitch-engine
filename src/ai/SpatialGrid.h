#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ge::ai
{
	/**
	 * A uniform grid over the ground for the AI's spatial questions: who is near this point, and how
	 * close does anyone come to this line (is the passing lane open). Items are dropped into square
	 * cells; a question only looks at the cells it can touch, not at every item.
	 *
	 * Cells are found by hashing their (x, y) index, so the grid has no edges: it works on the endless
	 * field as well as on the pitch, and empty space costs nothing. Rebuilt every frame (Clear, Insert):
	 * with tens of players that is cheaper than keeping it up to date as they move.
	 *
	 * Tags are bit masks chosen by the game (team, ball, ...); questions take a mask of the tags they care about.
	 */
	class SpatialGrid
	{
	public:
		struct Item
		{
			uint32_t Id = 0;
			uint32_t Tags = 0;
			DirectX::XMFLOAT2 Position = {};
		};

		explicit SpatialGrid(float cellSize = 400.f) : m_CellSize(cellSize) {}

		void Clear();
		void Insert(uint32_t id, uint32_t tags, const DirectX::XMFLOAT2& position);

		/** Every item with a matching tag within radius of the point. */
		void QueryRadius(const DirectX::XMFLOAT2& center, float radius, uint32_t tagMask, std::vector<Item>& out) const;

		/**
		 * How close the nearest matching item comes to the segment a-b (the "clearance" of a passing
		 * lane), looking no further than maxDistance (returned when nobody is closer). ignoreId is left
		 * out (the receiver himself). nearestId (optional) gets the closest item, or 0.
		 */
		float SegmentClearance(const DirectX::XMFLOAT2& a, const DirectX::XMFLOAT2& b, float maxDistance, uint32_t tagMask,
			uint32_t ignoreId = 0, uint32_t* nearestId = nullptr) const;

		size_t GetItemCount() const { return m_ItemCount; }
		float GetCellSize() const { return m_CellSize; }

		/** Distance from p to the segment a-b. */
		static float DistanceToSegment(const DirectX::XMFLOAT2& p, const DirectX::XMFLOAT2& a, const DirectX::XMFLOAT2& b);

	private:
		int CellOf(float coordinate) const;
		static uint64_t Key(int x, int y) { return ((uint64_t)(uint32_t)x << 32) | (uint32_t)y; }

		float m_CellSize;
		std::unordered_map<uint64_t, std::vector<Item>> m_Cells;
		size_t m_ItemCount = 0;
	};
}
