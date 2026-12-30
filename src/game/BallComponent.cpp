#include "game/BallComponent.h"

#include "game/SoundEvents.h"
#include "core/Json.h"
#include "game/Prefabs.h"
#include "render/MeshRenderer.h"
#include "scene/GameObject.h"
#include "scene/Scene.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge
{
	namespace
	{
		/** Physics runs in steps of at most this, whatever the frame rate, so a slow frame cannot tunnel. */
		constexpr float kMaxStep = 1.f / 120.f;
	}

	void BallComponent::OnValidate()
	{
		Radius = std::max(Radius, 1.f);
		RollingDeceleration = std::max(RollingDeceleration, 1.f);
		SpeedDrag = std::max(SpeedDrag, 0.f);
		GrassFactor = std::clamp(GrassFactor, 0.1f, 5.f);
		BounceRestitution = std::clamp(BounceRestitution, 0.f, 1.f);
		BounceGrip = std::clamp(BounceGrip, 0.f, 1.f);
		if (GameObject* owner = GetOwner())
		{
			if (MeshRenderer* renderer = owner->GetComponent<MeshRenderer>())
			{
				if (MeshPart* part = renderer->FindPart(prefab::kBallPart))
				{
					part->Scale = { Radius, Radius, Radius };
				}
			}
		}
	}

	float BallComponent::GetWorldRadius() const
	{
		const GameObject* owner = GetOwner();
		return Radius * (owner != nullptr ? owner->GetTransform().Scale.z : 1.f);
	}

	XMFLOAT3 BallComponent::GetCenter() const
	{
		const GameObject* owner = GetOwner();
		return owner != nullptr ? owner->GetTransform().Position : XMFLOAT3{ 0.f, 0.f, 0.f };
	}

	float BallComponent::GetDecelerationAt(float speed) const
	{
		return (RollingDeceleration + std::max(speed, 0.f) * SpeedDrag) * GrassFactor;
	}

	float BallComponent::GetRollDistance(float fromSpeed, float toSpeed) const
	{
		// dv/dt = -G (a + k v), solved for the distance:
		//   (1/G) [ (v0 - v1) / k  -  a / k^2  ln((a + k v0) / (a + k v1)) ]
		fromSpeed = std::max(fromSpeed, 0.f);
		toSpeed = std::clamp(toSpeed, 0.f, fromSpeed);
		const double g = GrassFactor;
		const double a = std::max((double)RollingDeceleration, 1.0);
		const double k = SpeedDrag;
		const double v0 = fromSpeed;
		const double v1 = toSpeed;
		if (k < 1e-4)
		{
			return (float)((v0 * v0 - v1 * v1) / (2.0 * a * g));
		}
		return (float)(((v0 - v1) / k - (a / (k * k)) * std::log((a + k * v0) / (a + k * v1))) / g);
	}

	float BallComponent::GetRollTime(float fromSpeed, float toSpeed) const
	{
		// dv/dt = -G (a + k v)  =>  t = ln((a + k v0) / (a + k v1)) / (G k)
		fromSpeed = std::max(fromSpeed, 0.f);
		toSpeed = std::clamp(toSpeed, 0.f, fromSpeed);
		const double g = GrassFactor;
		const double a = std::max((double)RollingDeceleration, 1.0);
		const double k = SpeedDrag;
		if (k < 1e-4)
		{
			return (float)((fromSpeed - toSpeed) / (a * g));
		}
		return (float)(std::log((a + k * fromSpeed) / (a + k * toSpeed)) / (g * k));
	}

	float BallComponent::GetSpeedAfter(float fromSpeed, float distance) const
	{
		if (GetRollDistance(fromSpeed, 0.f) <= distance)
		{
			return 0.f;
		}
		// The roll distance grows as the end speed falls: halve the interval until it matches.
		float low = 0.f;
		float high = std::max(fromSpeed, 0.f);
		for (int iteration = 0; iteration < 24; ++iteration)
		{
			const float mid = 0.5f * (low + high);
			if (GetRollDistance(fromSpeed, mid) > distance)
			{
				low = mid;
			}
			else
			{
				high = mid;
			}
		}
		return 0.5f * (low + high);
	}

	void BallComponent::LaunchAlongGround(const XMFLOAT3& velocity)
	{
		Velocity = { velocity.x, velocity.y, 0.f };
		m_Bend = Bend();
		if (GameObject* owner = GetOwner())
		{
			owner->GetTransform().Position.z = GetRestHeight();	// on the grass, not a hair above it
		}
	}

	void BallComponent::Launch(const XMFLOAT3& velocity)
	{
		Velocity = velocity;
		m_Bend = Bend();
	}

	void BallComponent::TeleportTo(const XMFLOAT3& center)
	{
		if (GameObject* owner = GetOwner())
		{
			owner->GetTransform().Position = center;
		}
		m_LastPosition = center;
		m_HasLastPosition = true;
	}

	void BallComponent::OnBeginPlay()
	{
		Velocity = { 0.f, 0.f, 0.f };
		m_Bend = Bend();
		m_HasLastPosition = false;
	}

	void BallComponent::SimulateStep(XMFLOAT3& position, XMFLOAT3& velocity, float dt, Bend* bend) const
	{
		if (bend != nullptr && bend->Length > 0.f && bend->Angle != 0.f)
		{
			// Side spin: the same turn for every cm of its way, in the air as on the grass.
			const float way = std::min(std::hypot(velocity.x, velocity.y) * dt, bend->Length);
			const float turn = bend->Angle * way / bend->Length;
			const float cosine = std::cos(turn);
			const float sine = std::sin(turn);
			velocity = { velocity.x * cosine - velocity.y * sine, velocity.x * sine + velocity.y * cosine, velocity.z };
			bend->Angle -= turn;
			bend->Length -= way;
		}

		const float restHeight = GetRestHeight();
		const bool onGround = position.z <= restHeight + 0.01f && velocity.z <= 0.f;

		if (!onGround)
		{
			// Flight.
			velocity.z -= Gravity * dt;
			position.x += velocity.x * dt;
			position.y += velocity.y * dt;
			position.z += velocity.z * dt;
			if (position.z > restHeight)
			{
				return;
			}

			// Landed this step.
			position.z = restHeight;
			if (velocity.z < -MaxHopSpeed)
			{
				// A real landing takes pace off. It comes back up if the rebound clears the grass,
				// otherwise it rolls on from here.
				const float rebound = -velocity.z * BounceRestitution;
				velocity.z = rebound >= MaxHopSpeed ? rebound : 0.f;
				velocity.x *= BounceGrip;
				velocity.y *= BounceGrip;
			}
			else
			{
				velocity.z = 0.f;
			}
			return;
		}

		// Rolling: straight on, slowed by the grass.
		position.z = restHeight;
		velocity.z = 0.f;
		const float speed = std::hypot(velocity.x, velocity.y);
		if (speed < StopSpeed)
		{
			velocity = { 0.f, 0.f, 0.f };
			return;
		}
		const float newSpeed = std::max(speed - GetDecelerationAt(speed) * dt, 0.f);
		velocity.x *= newSpeed / speed;
		velocity.y *= newSpeed / speed;
		position.x += velocity.x * dt;
		position.y += velocity.y * dt;
	}

	void BallComponent::RollBy(const XMFLOAT3& from, const XMFLOAT3& to)
	{
		GameObject* owner = GetOwner();
		const float dx = to.x - from.x;
		const float dy = to.y - from.y;
		const float distance = std::hypot(dx, dy);
		const float radius = GetWorldRadius();
		// Only on (or very near) the grass; a jump this big is a teleport, not a roll.
		if (owner == nullptr || distance < 0.001f || distance > 300.f || radius <= 0.f || to.z > GetRestHeight() + 2.f)
		{
			return;
		}

		// Rolling without slipping: the axis is up x direction, the angle is distance / radius.
		const XMVECTOR axis = XMVectorSet(-dy / distance, dx / distance, 0.f, 0.f);
		const XMVECTOR turn = XMQuaternionRotationAxis(axis, distance / radius);
		XMFLOAT4& spin = owner->GetTransform().Spin;
		XMStoreFloat4(&spin, XMQuaternionNormalize(XMQuaternionMultiply(XMLoadFloat4(&spin), turn)));
	}

	void BallComponent::Update(float deltaSeconds)
	{
		GameObject* owner = GetOwner();
		const Scene* scene = owner != nullptr ? owner->GetScene() : nullptr;
		if (scene == nullptr || !scene->IsPlaying() || deltaSeconds <= 0.f)
		{
			return;
		}

		XMFLOAT3& position = owner->GetTransform().Position;

		// Whatever moved the ball since last frame (the player carrying it) turns it too.
		if (m_HasLastPosition)
		{
			RollBy(m_LastPosition, position);
		}

		const int steps = std::max(1, (int)std::ceil(deltaSeconds / kMaxStep));
		const float dt = deltaSeconds / (float)steps;
		for (int i = 0; i < steps; ++i)
		{
			const XMFLOAT3 before = position;
			const float verticalBefore = Velocity.z;
			SimulateStep(position, Velocity, dt, &m_Bend);
			RollBy(before, position);

			// Landed this step: a bounce sound as loud as the landing was hard. (A ball held at the
			// player's feet drops half a centimetre a frame; far too soft to count.)
			const float restHeight = GetRestHeight();
			if (before.z > restHeight + 0.01f && position.z <= restHeight + 0.01f)
			{
				const float impactSpeed = -verticalBefore + Gravity * dt;
				if (impactSpeed > 80.f)
				{
					SoundEvents::Post(SoundEvent::Bounce, position, impactSpeed / 1000.f);
				}
			}
		}

		m_LastPosition = position;
		m_HasLastPosition = true;
	}

	void BallComponent::Save(Json& out, const SerializationContext& /*context*/) const
	{
		out["radius"] = Radius;
		out["mass"] = Mass;
		out["rollingDeceleration"] = RollingDeceleration;
		out["speedDrag"] = SpeedDrag;
		out["grassFactor"] = GrassFactor;
		out["stopSpeed"] = StopSpeed;
		out["bounceRestitution"] = BounceRestitution;
		out["bounceGrip"] = BounceGrip;
		out["maxHopSpeed"] = MaxHopSpeed;
	}

	void BallComponent::Load(const Json& in, const SerializationContext& /*context*/)
	{
		ReadField(in, "radius", Radius);
		ReadField(in, "mass", Mass);
		ReadField(in, "rollingDeceleration", RollingDeceleration);
		ReadField(in, "speedDrag", SpeedDrag);
		ReadField(in, "grassFactor", GrassFactor);
		ReadField(in, "stopSpeed", StopSpeed);
		ReadField(in, "bounceRestitution", BounceRestitution);
		ReadField(in, "bounceGrip", BounceGrip);
		ReadField(in, "maxHopSpeed", MaxHopSpeed);
	}
}
