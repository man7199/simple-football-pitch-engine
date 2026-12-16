#include "game/DeadZoneComponent.h"

#include "core/Json.h"
#include "game/Prefabs.h"
#include "render/MeshRenderer.h"
#include "scene/GameObject.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge
{
	void DeadZoneComponent::OnValidate()
	{
		Speed = std::max(Speed, 0.f);
		StartDistance = std::max(StartDistance, 100.f);
		WallHeight = std::max(WallHeight, 1.f);
		WallWidth = std::max(WallWidth, 100.f);

		// The wall is a box (half-extents 1): thin along the run direction (the object's +X), wide across it.
		if (GameObject* owner = GetOwner())
		{
			if (MeshRenderer* renderer = owner->GetComponent<MeshRenderer>())
			{
				if (MeshPart* wall = renderer->FindPart(prefab::kDeadZoneWallPart))
				{
					wall->Scale = { 6.f, 0.5f * WallWidth, 0.5f * WallHeight };
					wall->Offset = { 0.f, 0.f, 0.5f * WallHeight };
				}
			}
		}
	}

	void DeadZoneComponent::BeginRun(const XMFLOAT2& origin, const XMFLOAT2& direction, float startFront)
	{
		const float length = std::hypot(direction.x, direction.y);
		m_Direction = length > 0.0001f ? XMFLOAT2{ direction.x / length, direction.y / length } : XMFLOAT2{ 1.f, 0.f };
		m_Origin = origin;
		m_Front = startFront;
		m_Running = true;
		PlaceWall();
	}

	void DeadZoneComponent::Advance(float deltaSeconds)
	{
		if (!m_Running || deltaSeconds <= 0.f)
		{
			return;
		}
		m_Front += Speed * deltaSeconds;
		PlaceWall();
	}

	float DeadZoneComponent::GetGap(const XMFLOAT2& p) const
	{
		const float along = (p.x - m_Origin.x) * m_Direction.x + (p.y - m_Origin.y) * m_Direction.y;
		return along - m_Front;
	}

	float DeadZoneComponent::GetPlaneDistance() const
	{
		return m_Origin.x * m_Direction.x + m_Origin.y * m_Direction.y + m_Front;
	}

	void DeadZoneComponent::PlaceWall()
	{
		GameObject* owner = GetOwner();
		if (owner == nullptr)
		{
			return;
		}
		Transform& transform = owner->GetTransform();
		transform.Position = { m_Origin.x + m_Direction.x * m_Front, m_Origin.y + m_Direction.y * m_Front, 0.f };
		transform.Yaw = XMConvertToDegrees(std::atan2(m_Direction.y, m_Direction.x));
		transform.Pitch = 0.f;
		transform.Roll = 0.f;
	}

	void DeadZoneComponent::Save(JsonValue& out, const SerializationContext& /*context*/) const
	{
		out["speed"] = Speed;
		out["startDistance"] = StartDistance;
		out["wallHeight"] = WallHeight;
		out["wallWidth"] = WallWidth;
	}

	void DeadZoneComponent::Load(const JsonValue& in, const SerializationContext& /*context*/)
	{
		ReadField(in, "speed", Speed);
		ReadField(in, "startDistance", StartDistance);
		ReadField(in, "wallHeight", WallHeight);
		ReadField(in, "wallWidth", WallWidth);
		OnValidate();
	}
}
