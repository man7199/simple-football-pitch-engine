#include "game/BotComponent.h"

#include "core/Json.h"
#include "game/Figure.h"
#include "game/Prefabs.h"
#include "render/MeshRenderer.h"
#include "scene/GameObject.h"
#include "scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace ge
{
	namespace
	{
		struct Kit
		{
			DirectX::XMFLOAT3 Shirt;
			DirectX::XMFLOAT3 Shorts;
		};

		// Linear colours (the render target converts to sRGB).
		Kit GetKit(TeamSide side, BotRole role)
		{
			if (role == BotRole::Goalkeeper)
			{
				return side == TeamSide::Home
					? Kit{ { 0.55f, 0.50f, 0.02f }, { 0.02f, 0.02f, 0.02f } }	// yellow
					: Kit{ { 0.05f, 0.35f, 0.06f }, { 0.02f, 0.02f, 0.02f } };	// green
			}
			return side == TeamSide::Home
				? Kit{ { 0.50f, 0.03f, 0.03f }, { 0.80f, 0.80f, 0.80f } }		// red shirt, white shorts
				: Kit{ { 0.04f, 0.10f, 0.45f }, { 0.03f, 0.03f, 0.06f } };		// blue shirt, navy shorts
		}
	}

	void BotComponent::OnValidate()
	{
		ShirtNumber = std::clamp(ShirtNumber, 1, 99);
		RunSpeed = std::max(RunSpeed, 0.f);

		GameObject* owner = GetOwner();
		MeshRenderer* renderer = owner != nullptr ? owner->GetComponent<MeshRenderer>() : nullptr;
		if (renderer == nullptr)
		{
			return;
		}

		// Sleeves and socks are in the shirt colour (the figure has them; the old capsule bots do not).
		const Kit kit = GetKit(Side, Role);
		for (MeshPart& part : renderer->Parts)
		{
			if (part.Name == prefab::kShirtPart || part.Name == "SleeveL" || part.Name == "SleeveR"
				|| part.Name == "SockL" || part.Name == "SockR")
			{
				part.Color = kit.Shirt;
			}
			else if (part.Name == prefab::kShortsPart)
			{
				part.Color = kit.Shorts;
			}
		}
	}

	void BotComponent::Save(Json& out, const SerializationContext& /*context*/) const
	{
		out["side"] = ToString(Side);
		out["role"] = ToString(Role);
		out["shirtNumber"] = ShirtNumber;
		out["runSpeed"] = RunSpeed;
		out["kickStrength"] = KickStrength;
	}

	void BotComponent::Load(const Json& in, const SerializationContext& /*context*/)
	{
		std::string side = ToString(Side);
		std::string role = ToString(Role);
		ReadField(in, "side", side);
		ReadField(in, "role", role);
		Side = side == "Away" ? TeamSide::Away : TeamSide::Home;
		Role = role == "Goalkeeper" ? BotRole::Goalkeeper : BotRole::Outfield;
		ReadField(in, "shirtNumber", ShirtNumber);
		ReadField(in, "runSpeed", RunSpeed);
		ReadField(in, "kickStrength", KickStrength);
	}

	// ---- Movement ----

	namespace
	{
		float WrapDegrees(float angle)
		{
			angle = std::fmod(angle + 180.f, 360.f);
			return angle < 0.f ? angle + 180.f : angle - 180.f;
		}

		float YawTowards(const DirectX::XMFLOAT2& from, const DirectX::XMFLOAT2& to, float fallback)
		{
			const float dx = to.x - from.x;
			const float dy = to.y - from.y;
			return (dx * dx + dy * dy) < 1e-4f ? fallback : DirectX::XMConvertToDegrees(std::atan2(dy, dx));
		}
	}

	void BotComponent::PlaceAt(const DirectX::XMFLOAT2& ground, const DirectX::XMFLOAT2& lookAt)
	{
		GameObject* owner = GetOwner();
		if (owner == nullptr)
		{
			return;
		}
		Transform& transform = owner->GetTransform();
		transform.Position = { ground.x, ground.y, 0.f };
		transform.Yaw = YawTowards(ground, lookAt, transform.Yaw);
		m_Velocity = { 0.f, 0.f };
		m_HasMoveTarget = false;
		m_HeadYaw = 0.f;
		SetFaceTarget(lookAt);
		SetLookTarget(lookAt);
	}

	DirectX::XMFLOAT3 BotComponent::GetEyePosition() const
	{
		const GameObject* owner = GetOwner();
		const DirectX::XMFLOAT3 position = owner != nullptr ? owner->GetTransform().Position : DirectX::XMFLOAT3{};
		return { position.x, position.y, position.z + kEyeHeight };
	}

	float BotComponent::GetLookYaw() const
	{
		const GameObject* owner = GetOwner();
		return WrapDegrees((owner != nullptr ? owner->GetTransform().Yaw : 0.f) + m_HeadYaw);
	}

	void BotComponent::Nudge(const DirectX::XMFLOAT2& offset)
	{
		GameObject* owner = GetOwner();
		const float length = std::sqrt(offset.x * offset.x + offset.y * offset.y);
		if (owner == nullptr || length <= 0.f)
		{
			return;
		}
		owner->GetTransform().Position.x += offset.x;
		owner->GetTransform().Position.y += offset.y;
		const float nx = offset.x / length;
		const float ny = offset.y / length;
		const float into = m_Velocity.x * nx + m_Velocity.y * ny;
		if (into < 0.f)
		{
			m_Velocity.x -= nx * into;
			m_Velocity.y -= ny * into;
		}
	}

	void BotComponent::MoveToward(const DirectX::XMFLOAT2& target, float speed, bool brakeInTime, float slowFrom)
	{
		m_SlowFrom = slowFrom;
		m_MoveTarget = target;
		m_HasMoveTarget = true;
		m_MaxSpeed = std::max(speed, 0.f);
		m_BrakeInTime = brakeInTime;
	}

	void BotComponent::Update(float deltaSeconds)
	{
		GameObject* owner = GetOwner();
		if (owner == nullptr || deltaSeconds <= 0.f)
		{
			return;
		}
		Transform& transform = owner->GetTransform();
		const DirectX::XMFLOAT2 position = { transform.Position.x, transform.Position.y };

		// ---- What the bot wants to do (AFootballBot::Tick) ----
		float inputX = 0.f;
		float inputY = 0.f;
		if (m_HasMoveTarget)
		{
			const float dx = m_MoveTarget.x - position.x;
			const float dy = m_MoveTarget.y - position.y;
			const float distance = std::sqrt(dx * dx + dy * dy);
			if (distance > 25.f)
			{
				// Ease off just before arriving so it does not overshoot and jitter around the spot. Braking in
				// time: no faster than the speed that still stops 25 cm off it, v^2 = 2 a d (the slowing down
				// happens at kMaxAcceleration while it still wants to move; 80% of that, to have some spare).
				float scale = std::clamp(distance / 80.f, 0.3f, 1.f);
				if (m_BrakeInTime)
				{
					const float stoppable = std::sqrt(2.f * 0.8f * kMaxAcceleration * (distance - 25.f));
					scale = m_MaxSpeed > 0.f ? std::min(stoppable / m_MaxSpeed, 1.f) : 0.f;
				}
				if (m_SlowFrom > 25.f && distance < m_SlowFrom)
				{
					// Slowing evenly from slowFrom: the speed that falls to nothing at 25 cm (v ~ sqrt(d)).
					scale = std::min(scale, std::sqrt((distance - 25.f) / (m_SlowFrom - 25.f)));
				}
				inputX = dx / distance * scale;
				inputY = dy / distance * scale;
			}
		}

		// ---- Character movement: accelerate towards the wanted velocity, brake when there is no input ----
		const float wantedX = inputX * m_MaxSpeed;
		const float wantedY = inputY * m_MaxSpeed;
		const bool hasInput = (inputX != 0.f || inputY != 0.f);
		const float rate = (hasInput ? kMaxAcceleration : kBrakingDeceleration) * deltaSeconds;
		const float diffX = wantedX - m_Velocity.x;
		const float diffY = wantedY - m_Velocity.y;
		const float diff = std::sqrt(diffX * diffX + diffY * diffY);
		if (m_Lunging)
		{
			// A tackle's lunge is a burst, not a run: straight to its speed (asked for every frame of it).
			m_Velocity = m_LungeVelocity;
			m_Lunging = false;
		}
		else if (diff <= rate)
		{
			m_Velocity = { wantedX, wantedY };
		}
		else
		{
			m_Velocity.x += diffX / diff * rate;
			m_Velocity.y += diffY / diff * rate;
		}
		transform.Position.x += m_Velocity.x * deltaSeconds;
		transform.Position.y += m_Velocity.y * deltaSeconds;

		// ---- Turning ----
		if (hasInput && !(m_FaceWhileMoving && m_HasFaceTarget))
		{
			// Orient rotation to movement, at the rotation rate.
			const float wantedYaw = DirectX::XMConvertToDegrees(std::atan2(inputY, inputX));
			const float delta = WrapDegrees(wantedYaw - transform.Yaw);
			const float step = kTurnRate * deltaSeconds;
			transform.Yaw = WrapDegrees(transform.Yaw + std::clamp(delta, -step, step));
		}
		else if (m_HasFaceTarget)
		{
			// Standing (or facing up to somebody while he moves): turn to watch the face target (RInterpTo).
			const float wantedYaw = YawTowards({ transform.Position.x, transform.Position.y }, m_FaceTarget, transform.Yaw);
			const float delta = WrapDegrees(wantedYaw - transform.Yaw);
			transform.Yaw = WrapDegrees(transform.Yaw + delta * std::clamp(deltaSeconds * kFaceTurnSpeed, 0.f, 1.f));
		}

		// ---- The head: towards the look target, faster than the body, within its reach ----
		if (m_HasLookTarget)
		{
			const float wanted = WrapDegrees(YawTowards({ transform.Position.x, transform.Position.y }, m_LookTarget, transform.Yaw) - transform.Yaw);
			const float clamped = std::clamp(wanted, -kMaxHeadYaw, kMaxHeadYaw);
			const float step = m_HeadTurnRate * deltaSeconds;
			m_HeadYaw += std::clamp(clamped - m_HeadYaw, -step, step);
		}
		else
		{
			m_HeadYaw += std::clamp(-m_HeadYaw, -m_HeadTurnRate * deltaSeconds, m_HeadTurnRate * deltaSeconds);
		}

		Animate(deltaSeconds);
	}

	static_assert(BotComponent::kKickStrikeTime == figure::kKickStrikeTime, "the Game Manager times the pass with the bot's constant");

	void BotComponent::Animate(float deltaSeconds)
	{
		// Only in play mode: in the editor the figure keeps the pose it was saved in, and posing it there
		// would mark the scene as changed every frame.
		GameObject* owner = GetOwner();
		Scene* scene = owner != nullptr ? owner->GetScene() : nullptr;
		MeshRenderer* renderer = owner != nullptr ? owner->GetComponent<MeshRenderer>() : nullptr;
		if (scene == nullptr || !scene->IsPlaying())
		{
			return;
		}

		// The legs turn over once per stride, so the feet keep pace with the ground at any speed; the
		// stride itself lengthens from a jog (~2.5 m/s) to a sprint (~6 m/s). The phase runs with or
		// without a figure to pose: the footsteps go by it (GetRunPhase).
		const float speed = std::sqrt(m_Velocity.x * m_Velocity.x + m_Velocity.y * m_Velocity.y);
		const float run = std::clamp((speed - 250.f) / 350.f, 0.f, 1.f);
		const float stride = figure::GetStrideLength(run);
		// Going backwards while he faces somebody: the same steps the other way round.
		const float yaw = DirectX::XMConvertToRadians(owner->GetTransform().Yaw);
		const bool backwards = m_FaceWhileMoving && m_Velocity.x * std::cos(yaw) + m_Velocity.y * std::sin(yaw) < -0.3f * speed;
		const float turn = DirectX::XM_2PI * speed * deltaSeconds / stride;
		m_RunPhase = std::fmod(m_RunPhase + (backwards ? DirectX::XM_2PI - std::fmod(turn, DirectX::XM_2PI) : turn), DirectX::XM_2PI);
		if (renderer == nullptr || !figure::Has(*renderer))
		{
			return;
		}

		// Fade the motion in and out over about a fifth of a second, so starting and stopping do not snap.
		const float wantedAmount = std::clamp(speed / 150.f, 0.f, 1.f);
		m_RunAmount += (wantedAmount - m_RunAmount) * std::clamp(deltaSeconds * 10.f, 0.f, 1.f);

		figure::Pose pose = figure::RunCycle(m_RunPhase, m_RunAmount, run);
		pose.HeadYaw = m_HeadYaw;

		// Held arm poses (shielding, folded) ease in and out over about a quarter of a second.
		const float ease = std::clamp(deltaSeconds * 8.f, 0.f, 1.f);
		m_ShieldAmount += ((m_HeldPose == 1 ? 1.f : 0.f) - m_ShieldAmount) * ease;
		m_FoldAmount += ((m_HeldPose == 2 ? 1.f : 0.f) - m_FoldAmount) * ease;
		m_HandsUpAmount += ((m_HeldPose == 5 ? 1.f : 0.f) - m_HandsUpAmount) * ease;
		figure::BlendShieldArms(pose, m_ShieldAmount);
		figure::BlendFoldedArms(pose, m_FoldAmount);
		figure::BlendHandsUp(pose, m_HandsUpAmount);
		// The tackle's poses: the crouch eases in like the others (it is the tell, it should be seen
		// coming), the lunge snaps in four times as fast.
		m_CrouchAmount += ((m_HeldPose == 3 ? 1.f : 0.f) - m_CrouchAmount) * ease;
		m_LungeAmount += ((m_HeldPose == 4 ? 1.f : 0.f) - m_LungeAmount) * std::clamp(deltaSeconds * 32.f, 0.f, 1.f);
		figure::BlendCrouch(pose, m_CrouchAmount);
		figure::BlendLunge(pose, m_LungeAmount);
		if (m_KickTime >= 0.f)
		{
			m_KickTime += deltaSeconds;
			figure::AddKick(pose, m_KickTime);
			if (m_KickTime > figure::kKickDuration)
			{
				m_KickTime = -1.f;
			}
		}
		figure::Apply(*renderer, pose);
	}
}
