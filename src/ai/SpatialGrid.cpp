#include "ai/SpatialGrid.h"

#include <algorithm>
#include <cmath>

namespace ge::ai
{
	int SpatialGrid::CellOf(float coordinate) const
	{
		return (int)std::floor(coordinate / m_CellSize);
	}

	void SpatialGrid::Clear()
	{
		// Keep the cells' memory for next frame; only empty them.
		for (auto& cell : m_Cells)
		{
			cell.second.clear();
		}
		m_ItemCount = 0;
	}

	void SpatialGrid::Insert(uint32_t id, uint32_t tags, const DirectX::XMFLOAT2& position)
	{
		m_Cells[Key(CellOf(position.x), CellOf(position.y))].push_back({ id, tags, position });
		++m_ItemCount;
	}

	void SpatialGrid::QueryRadius(const DirectX::XMFLOAT2& center, float radius, uint32_t tagMask, std::vector<Item>& out) const
	{
		const int minX = CellOf(center.x - radius);
		const int maxX = CellOf(center.x + radius);
		const int minY = CellOf(center.y - radius);
		const int maxY = CellOf(center.y + radius);
		for (int x = minX; x <= maxX; ++x)
		{
			for (int y = minY; y <= maxY; ++y)
			{
				const auto found = m_Cells.find(Key(x, y));
				if (found == m_Cells.end())
				{
					continue;
				}
				for (const Item& item : found->second)
				{
					if ((item.Tags & tagMask) != 0
						&& std::hypot(item.Position.x - center.x, item.Position.y - center.y) <= radius)
					{
						out.push_back(item);
					}
				}
			}
		}
	}

	float SpatialGrid::DistanceToSegment(const DirectX::XMFLOAT2& p, const DirectX::XMFLOAT2& a, const DirectX::XMFLOAT2& b)
	{
		const float abX = b.x - a.x;
		const float abY = b.y - a.y;
		const float lengthSquared = abX * abX + abY * abY;
		float t = lengthSquared > 1e-6f ? ((p.x - a.x) * abX + (p.y - a.y) * abY) / lengthSquared : 0.f;
		t = std::clamp(t, 0.f, 1.f);
		return std::hypot(p.x - (a.x + abX * t), p.y - (a.y + abY * t));
	}

	float SpatialGrid::SegmentClearance(const DirectX::XMFLOAT2& a, const DirectX::XMFLOAT2& b, float maxDistance, uint32_t tagMask,
		uint32_t ignoreId, uint32_t* nearestId) const
	{
		if (nearestId != nullptr)
		{
			*nearestId = 0;
		}
		// Only the cells within maxDistance of the segment's bounding box can hold anything closer.
		const int minX = CellOf(std::min(a.x, b.x) - maxDistance);
		const int maxX = CellOf(std::max(a.x, b.x) + maxDistance);
		const int minY = CellOf(std::min(a.y, b.y) - maxDistance);
		const int maxY = CellOf(std::max(a.y, b.y) + maxDistance);

		float best = maxDistance;
		for (int x = minX; x <= maxX; ++x)
		{
			for (int y = minY; y <= maxY; ++y)
			{
				const auto found = m_Cells.find(Key(x, y));
				if (found == m_Cells.end())
				{
					continue;
				}
				for (const Item& item : found->second)
				{
					if ((item.Tags & tagMask) == 0 || item.Id == ignoreId)
					{
						continue;
					}
					const float distance = DistanceToSegment(item.Position, a, b);
					if (distance < best)
					{
						best = distance;
						if (nearestId != nullptr)
						{
							*nearestId = item.Id;
						}
					}
				}
			}
		}
		return best;
	}
}
