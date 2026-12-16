#include "game/GrassFootprints.h"

#include "game/BallComponent.h"
#include "game/BotComponent.h"
#include "game/PlayerComponent.h"
#include "scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <iterator>

using namespace DirectX;

namespace ge
{
	namespace
	{
		/** How strongly the pressed blades are combed along the motion: 0 standing, 1 from 3 m/s. */
		float LieAmount(float speed)
		{
			return std::clamp(speed / 300.f, 0.f, 1.f);
		}
	}

	void GrassFootprints::Collect(const Scene& scene, float deltaSeconds, const Settings& settings, std::vector<shader::GrassStamp>& out)
	{
		if (!scene.IsPlaying() || deltaSeconds <= 0.f)
		{
			return;	// paused: nothing moves, nothing is marked (positions are kept for when it goes on)
		}

		for (auto& entry : m_Tracked)
		{
			entry.second.Seen = false;
		}

		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			if (!object->IsActive())
			{
				continue;
			}
			const GameObject::Id id = object->GetId();
			const XMFLOAT3 position = object->GetTransform().Position;

			if (const BallComponent* ball = object->GetComponent<BallComponent>())
			{
				auto found = m_Tracked.find(id);
				if (found == m_Tracked.end())
				{
					Tracked fresh;
					fresh.Last = position;
					fresh.Seen = true;
					m_Tracked.emplace(id, fresh);
					continue;	// no previous position yet
				}
				Tracked& tracked = found->second;
				const XMFLOAT3 from = tracked.Last;
				tracked.Last = position;
				tracked.Seen = true;

				const float distance = std::hypot(position.x - from.x, position.y - from.y);
				const float radius = ball->GetWorldRadius();
				const bool onGrass = position.z - radius < settings.GrassHeight;
				if (!onGrass || distance > kTeleportDistance || out.size() >= GRASS_MAX_STAMPS)
				{
					continue;
				}

				// The ball presses a circle a little wider than its contact patch, along the whole way it
				// rolled this frame. A ball at rest keeps its patch pressed.
				const float speed = distance / deltaSeconds;
				const XMFLOAT2 direction = distance > 0.01f ? XMFLOAT2{ (position.x - from.x) / distance, (position.y - from.y) / distance } : XMFLOAT2{ 0.f, 0.f };
				shader::GrassStamp stamp;
				stamp.Start = { from.x, from.y };
				stamp.End = { position.x, position.y };
				stamp.Radius = std::max(radius * 1.1f, 6.f);
				stamp.Press = 1.f;
				stamp.Wear = settings.WearPerMetre * distance / 100.f;
				stamp.Lie = { direction.x * LieAmount(speed), direction.y * LieAmount(speed) };
				out.push_back(stamp);
				continue;
			}

			if (object->GetComponent<PlayerComponent>() != nullptr)
			{
				StampFootsteps(id, position, position.z < 1.f, deltaSeconds, settings, out);
			}
			else if (object->GetComponent<BotComponent>() != nullptr)
			{
				StampFootsteps(id, position, true, deltaSeconds, settings, out);
			}
		}

		// Objects that are gone (or hidden) start fresh if they come back.
		for (auto it = m_Tracked.begin(); it != m_Tracked.end();)
		{
			it = it->second.Seen ? std::next(it) : m_Tracked.erase(it);
		}
	}

	void GrassFootprints::StampFootsteps(GameObject::Id id, const XMFLOAT3& position, bool onGround, float deltaSeconds,
		const Settings& settings, std::vector<shader::GrassStamp>& out)
	{
		auto found = m_Tracked.find(id);
		if (found == m_Tracked.end())
		{
			Tracked fresh;
			fresh.Last = position;
			fresh.Seen = true;
			m_Tracked.emplace(id, fresh);
			return;
		}
		Tracked& tracked = found->second;
		tracked.Seen = true;

		const float dx = position.x - tracked.Last.x;
		const float dy = position.y - tracked.Last.y;
		const float distance = std::hypot(dx, dy);
		tracked.Last = position;
		if (distance > kTeleportDistance || !onGround || distance < 0.01f)
		{
			if (distance > kTeleportDistance)
			{
				tracked.SinceStep = 0.f;
			}
			return;
		}

		tracked.SinceStep += distance;
		if (tracked.SinceStep < kStepLength || out.size() >= GRASS_MAX_STAMPS)
		{
			return;
		}
		tracked.SinceStep = 0.f;
		tracked.LeftFoot = !tracked.LeftFoot;

		// A sole: 20 cm heel to toe, 11 cm wide, beside the path on the side of this foot.
		const XMFLOAT2 forward = { dx / distance, dy / distance };
		const XMFLOAT2 left = { -forward.y, forward.x };
		const float side = tracked.LeftFoot ? kFootSpacing : -kFootSpacing;
		const XMFLOAT2 centre = { position.x + left.x * side, position.y + left.y * side };
		const float speed = distance / deltaSeconds;

		shader::GrassStamp stamp;
		stamp.Start = { centre.x - forward.x * 9.f, centre.y - forward.y * 9.f };
		stamp.End = { centre.x + forward.x * 9.f, centre.y + forward.y * 9.f };
		stamp.Radius = 5.5f;
		stamp.Press = 1.f;
		stamp.Wear = settings.FootprintWear;
		stamp.Lie = { forward.x * LieAmount(speed), forward.y * LieAmount(speed) };
		out.push_back(stamp);
	}
}
