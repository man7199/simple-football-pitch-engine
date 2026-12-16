#include "render/DebugDraw.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge
{
	DebugDraw& DebugDraw::Get()
	{
		static DebugDraw instance;
		return instance;
	}

	void DebugDraw::AddLine(const XMFLOAT3& a, const XMFLOAT3& b, uint32_t color, float thickness)
	{
		if (Enabled && m_Lines.size() < 65536)
		{
			m_Lines.push_back({ a, b, color, thickness });
		}
	}

	void DebugDraw::AddCircle(const XMFLOAT3& center, float radius, uint32_t color, int segments, float thickness)
	{
		if (!Enabled || segments < 3)
		{
			return;
		}
		XMFLOAT3 previous = { center.x + radius, center.y, center.z };
		for (int i = 1; i <= segments; ++i)
		{
			const float angle = XM_2PI * (float)i / (float)segments;
			const XMFLOAT3 next = { center.x + radius * std::cos(angle), center.y + radius * std::sin(angle), center.z };
			AddLine(previous, next, color, thickness);
			previous = next;
		}
	}

	void DebugDraw::AddCone(const XMFLOAT3& origin, float yawDegrees, float halfAngleDegrees, float range, uint32_t color, float thickness)
	{
		if (!Enabled)
		{
			return;
		}
		const float yaw = XMConvertToRadians(yawDegrees);
		const float half = XMConvertToRadians(halfAngleDegrees);
		const int segments = 16;
		XMFLOAT3 previous = {};
		for (int i = 0; i <= segments; ++i)
		{
			const float angle = yaw - half + 2.f * half * (float)i / (float)segments;
			const XMFLOAT3 point = { origin.x + range * std::cos(angle), origin.y + range * std::sin(angle), origin.z };
			if (i == 0 || i == segments)
			{
				AddLine(origin, point, color, thickness);
			}
			if (i > 0)
			{
				AddLine(previous, point, color, thickness);
			}
			previous = point;
		}
	}

	void DebugDraw::AddPoint(const XMFLOAT3& p, float size, uint32_t color, float thickness)
	{
		AddLine({ p.x - size, p.y, p.z }, { p.x + size, p.y, p.z }, color, thickness);
		AddLine({ p.x, p.y - size, p.z }, { p.x, p.y + size, p.z }, color, thickness);
		AddLine({ p.x, p.y, p.z - size }, { p.x, p.y, p.z + size }, color, thickness);
	}

	void DebugDraw::AddArrow(const XMFLOAT3& a, const XMFLOAT3& b, uint32_t color, float thickness)
	{
		AddLine(a, b, color, thickness);
		const float dx = b.x - a.x;
		const float dy = b.y - a.y;
		const float length = std::hypot(dx, dy);
		if (length < 1.f)
		{
			return;
		}
		const float head = std::min(40.f, 0.3f * length);
		const float ux = dx / length;
		const float uy = dy / length;
		AddLine(b, { b.x - ux * head - uy * head * 0.5f, b.y - uy * head + ux * head * 0.5f, b.z }, color, thickness);
		AddLine(b, { b.x - ux * head + uy * head * 0.5f, b.y - uy * head - ux * head * 0.5f, b.z }, color, thickness);
	}

	void DebugDraw::AddText(const XMFLOAT3& position, std::string text, uint32_t color)
	{
		if (Enabled && m_Labels.size() < 4096)
		{
			m_Labels.push_back({ position, std::move(text), color });
		}
	}

	void DebugDraw::Clear()
	{
		m_Lines.clear();
		m_Labels.clear();
	}
}
