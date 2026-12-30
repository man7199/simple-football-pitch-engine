#include "game/PlayerComponent.h"

#include "game/SoundEvents.h"
#include "core/Input.h"
#include "game/BallComponent.h"
#include "game/BotComponent.h"
#include "game/Figure.h"
#include "render/MeshRenderer.h"
#include "scene/Scene.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge
{
	namespace
	{
		// Virtual key codes (the same numbers as Windows' VK_ names; letters are their capitals).
		constexpr int kKeySpace = 0x20;
		constexpr int kMouseLeft = 0;
		constexpr int kMouseRight = 1;

		// UBallKickComponent
		constexpr float kGroundPassPitch = 2.f;		// degrees; looking up less than this still plays it along the ground
		constexpr float kLiftFadeInPitch = 6.f;		// KickLift fades in over this many degrees above that
		constexpr float kPredictStep = 0.02f;
		constexpr float kPredictMaxTime = 10.f;
		constexpr int kStepsPerPathPoint = 10;		// a path point every 0.2 s

		/** UE's FMath::FInterpTo. */
		float InterpTo(float current, float target, float deltaSeconds, float speed)
		{
			if (speed <= 0.f)
			{
				return target;
			}
			return current + (target - current) * std::clamp(deltaSeconds * speed, 0.f, 1.f);
		}
	}

	BallComponent* PlayerComponent::GetBall() const
	{
		const GameObject* owner = GetOwner();
		const Scene* scene = owner != nullptr ? owner->GetScene() : nullptr;
		GameObject* ball = scene != nullptr ? scene->Find(Ball) : nullptr;
		return ball != nullptr && ball->IsActive() ? ball->GetComponent<BallComponent>() : nullptr;
	}

	XMFLOAT3 PlayerComponent::GetEyePosition() const
	{
		const XMFLOAT3& feet = GetOwner()->GetTransform().Position;
		XMFLOAT3 eye = { feet.x, feet.y, feet.z + EyeHeight };
		if (m_ShakeStrength > 0.f)
		{
			// A short, fast, fading jolt (a third of a second): uneven sines so it does not look like a wobble.
			const float fade = std::max(1.f - m_ShakeTime / 0.35f, 0.f);
			const float amount = 4.f * m_ShakeStrength * fade * fade;
			eye.x += amount * std::sin(m_ShakeTime * 71.f);
			eye.y += amount * std::sin(m_ShakeTime * 53.f + 1.3f);
			eye.z += amount * 0.6f * std::sin(m_ShakeTime * 89.f + 0.4f);
		}
		return eye;
	}

	XMFLOAT2 PlayerComponent::GetGroundPosition() const
	{
		const XMFLOAT3& feet = GetOwner()->GetTransform().Position;
		return { feet.x, feet.y };
	}

	float PlayerComponent::GetScanYaw() const
	{
		return XMConvertToRadians(m_ScanYawDegrees);
	}

	void PlayerComponent::SetView(float yawRadians, float pitchRadians)
	{
		const float limit = XMConvertToRadians(89.f);
		m_Yaw = yawRadians;
		m_Pitch = std::clamp(pitchRadians, -limit, limit);
		GetOwner()->GetTransform().Yaw = XMConvertToDegrees(m_Yaw);
	}

	void PlayerComponent::PlaceAt(const XMFLOAT2& ground)
	{
		GetOwner()->GetTransform().Position = { ground.x, ground.y, 0.f };
		m_Velocity = { 0.f, 0.f, 0.f };
		m_DashTimeLeft = 0.f;
	}

	void PlayerComponent::OnBeginPlay()
	{
		m_Velocity = { 0.f, 0.f, 0.f };
		m_ScanYawDegrees = 0.f;
		m_WiderView = 0.f;
		m_DashTimeLeft = 0.f;
		m_Charging = false;
		m_Charge = 0.f;
		m_IgnoreUntilReleased = true;	// the click on Play is not a kick
	}

	void PlayerComponent::Update(float deltaSeconds)
	{
		const GameObject* owner = GetOwner();
		const Scene* scene = owner != nullptr ? owner->GetScene() : nullptr;
		if (scene == nullptr || !scene->IsPlaying() || deltaSeconds <= 0.f)
		{
			return;	// edit mode, or paused: nothing moves, a charge in progress waits
		}
		if (m_ShakeStrength > 0.f)
		{
			m_ShakeTime += deltaSeconds;
			if (m_ShakeTime > 0.35f)
			{
				m_ShakeStrength = 0.f;
			}
		}
		UpdateLook(deltaSeconds);
		UpdateMovement(deltaSeconds);
		PushBall();
		UpdateKick(deltaSeconds);
		Animate(deltaSeconds);
	}

	void PlayerComponent::Animate(float deltaSeconds)
	{
		MeshRenderer* renderer = GetOwner()->GetComponent<MeshRenderer>();
		if (renderer == nullptr || !figure::Has(*renderer))
		{
			return;
		}
		// As a bot runs (BotComponent::Animate): a stride a step, longer from a jog to a sprint.
		const float speed = std::sqrt(m_Velocity.x * m_Velocity.x + m_Velocity.y * m_Velocity.y);
		const float run = std::clamp((speed - 250.f) / 350.f, 0.f, 1.f);
		m_RunPhase = std::fmod(m_RunPhase + XM_2PI * speed * deltaSeconds / figure::GetStrideLength(run), XM_2PI);
		const float wantedAmount = std::clamp(speed / 150.f, 0.f, 1.f);
		m_RunAmount += (wantedAmount - m_RunAmount) * std::clamp(deltaSeconds * 10.f, 0.f, 1.f);

		figure::Pose pose = figure::RunCycle(m_RunPhase, m_RunAmount, run);
		pose.HeadYaw = m_ScanYawDegrees;
		if (m_KickAnimTime >= 0.f)
		{
			m_KickAnimTime += deltaSeconds;
			figure::AddKick(pose, m_KickAnimTime);
			if (m_KickAnimTime > figure::kKickDuration)
			{
				m_KickAnimTime = -1.f;
			}
		}
		figure::ViewOptions view;
		view.HideHead = FirstPerson;
		view.Back = FirstPerson ? BodyBack : 0.f;
		figure::Apply(*renderer, pose, view);
	}

	// ---------------------------------------------------------------------------------------------
	// Look: the mouse turns the player, Q / E glance (UScanLookComponent)
	// ---------------------------------------------------------------------------------------------

	void PlayerComponent::UpdateLook(float deltaSeconds)
	{
		const GameInput& input = Input::Get();
		SetView(m_Yaw + input.GetMouseDeltaX() * LookSensitivity, m_Pitch - input.GetMouseDeltaY() * LookSensitivity);

		// Both keys together cancel out. Yaw grows to the right (towards +Y when facing +X), so left is negative.
		const float angle = ScanAngle + Boosts.ScanAngle;
		float target = 0.f;
		if (input.IsKeyDown('Q'))
		{
			target -= angle;
		}
		if (input.IsKeyDown('E'))
		{
			target += angle;
		}
		// Fast at first and easing in at the end, like a quick turn of the head.
		m_ScanYawDegrees = InterpTo(m_ScanYawDegrees, target, deltaSeconds, ScanSpeed * Boosts.ScanSpeed);
		// A wider view opens up over half a second or so, so that he sees it happen.
		m_WiderView = InterpTo(m_WiderView, Boosts.View, deltaSeconds, 5.f);
	}

	float PlayerComponent::GetWiderView() const
	{
		const float turned = std::fabs(m_ScanYawDegrees) / std::max(ScanAngle + Boosts.ScanAngle, 1.f);
		return m_WiderView + Boosts.ScanView * std::min(turned, 1.f);
	}

	// ---------------------------------------------------------------------------------------------
	// Movement: UCharacterMovementComponent's walking and falling, flat ground at z = 0
	// ---------------------------------------------------------------------------------------------

	void PlayerComponent::UpdateMovement(float deltaSeconds)
	{
		const GameInput& input = Input::Get();
		XMFLOAT3& feet = GetOwner()->GetTransform().Position;
		const bool onGround = feet.z <= 0.f && m_Velocity.z <= 0.f;

		// Input along the body's facing (not the glance), like AddMovementInput with the control yaw.
		const float forwardInput = (input.IsKeyDown('W') ? 1.f : 0.f) - (input.IsKeyDown('S') ? 1.f : 0.f);
		const float rightInput = (input.IsKeyDown('D') ? 1.f : 0.f) - (input.IsKeyDown('A') ? 1.f : 0.f);
		const XMFLOAT2 forward = { std::cos(m_Yaw), std::sin(m_Yaw) };
		const XMFLOAT2 right = { -forward.y, forward.x };
		XMFLOAT2 wish = { forward.x * forwardInput + right.x * rightInput, forward.y * forwardInput + right.y * rightInput };
		const float wishLength = std::hypot(wish.x, wish.y);
		if (wishLength > 1.f)
		{
			wish.x /= wishLength;
			wish.y /= wishLength;
		}
		const bool hasInput = wishLength > 0.01f;

		XMFLOAT2 velocity = { m_Velocity.x, m_Velocity.y };
		float speed = std::hypot(velocity.x, velocity.y);
		const float speedBefore = speed;

		// A dash: the walk speed times DashSpeedScale for DashTime, with the ball at his feet (the Game
		// Manager carries it along). It starts at that speed at once (a burst), ends early if he no longer
		// has the ball (a pass), and afterwards he slows back to a walk at the braking rate, not all at once.
		m_DashTimeLeft = CanDash ? std::max(m_DashTimeLeft - deltaSeconds, 0.f) : 0.f;
		if (onGround && CanDash && DashTime > 0.f && m_DashTimeLeft <= 0.f && input.WasKeyPressed(kKeySpace))
		{
			XMFLOAT2 direction = forward;
			if (hasInput)
			{
				const float length = std::hypot(wish.x, wish.y);
				direction = { wish.x / length, wish.y / length };
			}
			m_DashTimeLeft = DashTime;
			const float dashSpeed = MaxWalkSpeed * DashSpeedScale;
			velocity = { direction.x * dashSpeed, direction.y * dashSpeed };
			speed = dashSpeed;
		}
		const float runSpeed = MaxWalkSpeed * Boosts.Run;
		const float walkCap = m_DashTimeLeft > 0.f ? MaxWalkSpeed * DashSpeedScale : runSpeed;

		if (onGround)
		{
			if (hasInput)
			{
				// Friction turns the existing velocity towards the input (CalcVelocity), then accelerate.
				const float turn = std::min(deltaSeconds * GroundFriction, 1.f);
				const float wishSpeed = std::hypot(wish.x, wish.y);
				const XMFLOAT2 direction = { wish.x / wishSpeed, wish.y / wishSpeed };
				velocity.x -= (velocity.x - direction.x * speed) * turn;
				velocity.y -= (velocity.y - direction.y * speed) * turn;
				velocity.x += wish.x * MaxAcceleration * deltaSeconds;
				velocity.y += wish.y * MaxAcceleration * deltaSeconds;
				// Over the cap only while slowing down from a dash: then the cap comes down at the braking rate.
				float maxSpeed = walkCap * std::min(wishSpeed, 1.f);
				maxSpeed = std::max(maxSpeed, speedBefore - BrakingDeceleration * deltaSeconds);
				speed = std::hypot(velocity.x, velocity.y);
				if (speed > maxSpeed && speed > 0.f)
				{
					velocity.x *= maxSpeed / speed;
					velocity.y *= maxSpeed / speed;
				}
			}
			else if (speed > 0.f)
			{
				// Braking (ApplyVelocityBraking): friction proportional to speed plus a constant part, never reversing.
				const float friction = GroundFriction * BrakingFrictionFactor;
				const float newSpeed = std::max(speed - (friction * speed + BrakingDeceleration) * deltaSeconds, 0.f);
				velocity.x *= newSpeed / speed;
				velocity.y *= newSpeed / speed;
			}

			m_Velocity.z = 0.f;
		}
		else
		{
			// In the air only a little steering (AirControl), and no braking.
			velocity.x += wish.x * MaxAcceleration * AirControl * deltaSeconds;
			velocity.y += wish.y * MaxAcceleration * AirControl * deltaSeconds;
			speed = std::hypot(velocity.x, velocity.y);
			if (speed > runSpeed)
			{
				velocity.x *= runSpeed / speed;
				velocity.y *= runSpeed / speed;
			}
			m_Velocity.z -= Gravity * deltaSeconds;
		}

		m_Velocity.x = velocity.x;
		m_Velocity.y = velocity.y;
		feet.x += m_Velocity.x * deltaSeconds;
		feet.y += m_Velocity.y * deltaSeconds;
		feet.z += m_Velocity.z * deltaSeconds;
		if (feet.z <= 0.f)
		{
			feet.z = 0.f;
			m_Velocity.z = std::max(m_Velocity.z, 0.f);
		}

		ResolveBotCollisions(feet);

		// ENDLESS between stands: their barriers are walls.
		if (ClampToCorridor)
		{
			const float across = feet.x * CorridorSide.x + feet.y * CorridorSide.y - CorridorCentre;
			const float limit = std::max(CorridorHalfWidth - CapsuleRadius, 0.f);
			if (std::fabs(across) > limit)
			{
				const float push = across - std::copysign(limit, across);
				feet.x -= push * CorridorSide.x;
				feet.y -= push * CorridorSide.y;
				// Lose the speed into the wall, keep the speed along it.
				const float into = m_Velocity.x * CorridorSide.x + m_Velocity.y * CorridorSide.y;
				if (into * across > 0.f)
				{
					m_Velocity.x -= into * CorridorSide.x;
					m_Velocity.y -= into * CorridorSide.y;
				}
			}
		}

		// Stay on and around the pitch (there are no walls yet). In ENDLESS there is no edge.
		if (!ClampToArea)
		{
			return;
		}
		const float clampedX = std::clamp(feet.x, -AreaHalfSize.x, AreaHalfSize.x);
		const float clampedY = std::clamp(feet.y, -AreaHalfSize.y, AreaHalfSize.y);
		if (clampedX != feet.x)
		{
			m_Velocity.x = 0.f;
		}
		if (clampedY != feet.y)
		{
			m_Velocity.y = 0.f;
		}
		feet.x = clampedX;
		feet.y = clampedY;
	}

	// ---------------------------------------------------------------------------------------------
	// Bots are solid: the player stops against them instead of walking through
	// ---------------------------------------------------------------------------------------------

	void PlayerComponent::ResolveBotCollisions(XMFLOAT3& feet)
	{
		// Seen from above a standing person is about a circle, so each body is one: two bodies overlap when
		// their centres are closer than the two radii. (A box would catch on its corners when he runs past
		// a bot at an angle; circles slide off each other.) The player is moved straight out of the overlap
		// and loses the part of his speed that goes into the bot, keeping the part that goes past it. A bot
		// running into him therefore pushes him: he is the one moved out.
		const Scene* scene = GetOwner()->GetScene();
		if (scene == nullptr)
		{
			return;
		}
		const float minDistance = CapsuleRadius + BotComponent::kCapsuleRadius;
		for (const std::unique_ptr<GameObject>& object : scene->GetObjects())
		{
			if (!object->IsActive())
			{
				continue;
			}
			const BotComponent* bot = object->GetComponent<BotComponent>();
			if (bot == nullptr)
			{
				continue;
			}
			const XMFLOAT3& other = object->GetTransform().Position;
			float dx = feet.x - other.x;
			float dy = feet.y - other.y;
			float distance = std::hypot(dx, dy);
			if (distance >= minDistance)
			{
				continue;
			}
			if (distance < 0.01f)
			{
				// Exactly on top of each other: step back the way he came.
				dx = -std::cos(m_Yaw);
				dy = -std::sin(m_Yaw);
				distance = 1.f;
			}
			const XMFLOAT2 normal = { dx / distance, dy / distance };	// from the bot towards the player
			feet.x = other.x + normal.x * minDistance;
			feet.y = other.y + normal.y * minDistance;
			const float into = m_Velocity.x * normal.x + m_Velocity.y * normal.y;
			if (into < 0.f)
			{
				m_Velocity.x -= into * normal.x;
				m_Velocity.y -= into * normal.y;
			}
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Walking into the ball knocks it on (the capsule against the ball in UE)
	// ---------------------------------------------------------------------------------------------

	void PlayerComponent::PushBall()
	{
		BallComponent* ball = KnocksBall ? GetBall() : nullptr;
		if (ball == nullptr)
		{
			return;
		}
		GameObject* ballObject = ball->GetOwner();
		XMFLOAT3& center = ballObject->GetTransform().Position;
		const XMFLOAT3& feet = GetOwner()->GetTransform().Position;
		const float radius = ball->GetWorldRadius();
		if (center.z - radius > feet.z + CapsuleHeight || center.z + radius < feet.z)
		{
			return;	// over the player's head, or under his feet
		}

		const float minDistance = CapsuleRadius + radius;
		float dx = center.x - feet.x;
		float dy = center.y - feet.y;
		float distance = std::hypot(dx, dy);
		if (distance >= minDistance)
		{
			return;
		}
		if (distance < 0.01f)
		{
			dx = std::cos(m_Yaw);
			dy = std::sin(m_Yaw);
			distance = 1.f;
		}
		const XMFLOAT2 normal = { dx / distance, dy / distance };

		// Out of the capsule, then the part of the closing speed along the contact turned around.
		center.x = feet.x + normal.x * minDistance;
		center.y = feet.y + normal.y * minDistance;
		const float closing = (ball->Velocity.x - m_Velocity.x) * normal.x + (ball->Velocity.y - m_Velocity.y) * normal.y;
		if (closing < 0.f)
		{
			ball->Velocity.x -= (1.f + DribbleRestitution) * closing * normal.x;
			ball->Velocity.y -= (1.f + DribbleRestitution) * closing * normal.y;
			SoundEvents::Post(SoundEvent::Touch, center, -closing / 800.f);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Kick: UBallKickComponent
	// ---------------------------------------------------------------------------------------------

	float PlayerComponent::GetChargeFraction() const
	{
		return std::clamp(m_Charge / GetChargeTime(), 0.f, 1.f);
	}

	float PlayerComponent::GetPowerScale() const
	{
		return 1.f + (std::max(MaxPowerScale, 1.f) - 1.f) * GetChargeFraction();
	}

	void PlayerComponent::IgnoreKickUntilReleased()
	{
		m_IgnoreUntilReleased = true;
		m_Charging = false;
		m_Charge = 0.f;
	}

	void PlayerComponent::UpdateKick(float deltaSeconds)
	{
		const GameInput& input = Input::Get();
		if (!input.Enabled)
		{
			return;	// a menu is open: a charge in progress neither grows nor fires
		}

		// Press starts the charge, holding builds it, release kicks. A tap is a kick at base power.
		const bool keyDown = input.IsMouseButtonDown(kMouseLeft);
		if (m_IgnoreUntilReleased)
		{
			m_IgnoreUntilReleased = keyDown;
			m_KeyWasDown = keyDown;
			return;
		}

		if (m_Charging && input.WasMouseButtonPressed(kMouseRight))
		{
			// Thought better of it: no kick, a fake. The left button starts a new one only once it has
			// been let go.
			const float power = GetPowerScale();
			IgnoreKickUntilReleased();
			m_IgnoreUntilReleased = keyDown;
			m_KeyWasDown = keyDown;
			FakeKick(power);
			return;
		}

		if (keyDown && !m_KeyWasDown)
		{
			m_Charging = true;
			m_Charge = 0.f;
			m_ChargeHeld = 0.f;
		}
		else if (keyDown && m_Charging)
		{
			m_Charge = std::min(m_Charge + deltaSeconds, GetChargeTime());
			m_ChargeHeld += deltaSeconds;
		}
		else if (!keyDown && m_Charging)
		{
			const float power = GetPowerScale();
			m_Charging = false;
			m_Charge = 0.f;
			Kick(power);
		}
		m_KeyWasDown = keyDown;
	}

	BallComponent* PlayerComponent::FindBallInRange() const
	{
		BallComponent* ball = GetBall();
		if (ball == nullptr)
		{
			return nullptr;
		}
		// Measured from the capsule's centre, as UE's actor location.
		const XMFLOAT3& feet = GetOwner()->GetTransform().Position;
		const XMFLOAT3 center = ball->GetCenter();
		const float distance = std::hypot(center.x - feet.x, center.y - feet.y);
		const float height = center.z - (feet.z + 0.5f * CapsuleHeight);
		return distance <= KickRange && std::fabs(height) < 200.f ? ball : nullptr;
	}

	XMFLOAT3 PlayerComponent::GetKickDirection() const
	{
		// Looking down (how you see the ball at your feet) counts as level, and level is a true ground
		// pass. Looking up lifts the shot by the same angle, plus KickLift faded in over a few degrees.
		const float aimPitch = std::max(XMConvertToDegrees(m_Pitch), 0.f);
		const float liftAngle = XMConvertToDegrees(std::atan(KickLift));
		const float liftAmount = std::clamp((aimPitch - kGroundPassPitch) / kLiftFadeInPitch, 0.f, 1.f);
		const float elevation = aimPitch < kGroundPassPitch ? 0.f : std::clamp(aimPitch + liftAngle * liftAmount, 0.f, MaxKickAngle);

		// The scan turns only the view; a pass played while glancing goes where the player looks.
		const float yaw = m_Yaw + GetScanYaw();
		const float elevationRadians = XMConvertToRadians(elevation);
		return { std::cos(elevationRadians) * std::cos(yaw), std::cos(elevationRadians) * std::sin(yaw), std::sin(elevationRadians) };
	}

	bool PlayerComponent::Kick(float powerScale)
	{
		BallComponent* ball = FindBallInRange();
		if (ball == nullptr)
		{
			return false;
		}

		const XMFLOAT3 direction = GetKickDirection();
		const float speed = GetKickSpeed(powerScale);
		const XMFLOAT3 velocity = { direction.x * speed, direction.y * speed, direction.z * speed };

		// From rest, so the result does not depend on how the ball was moving.
		ball->Stop();
		if (direction.z < 0.001f)
		{
			ball->LaunchAlongGround(velocity);
		}
		else
		{
			ball->Launch(velocity);
		}
		ball->SetBend(PassBend);
		SoundEvents::Post(SoundEvent::Kick, ball->GetCenter(), speed / (KickSpeed * std::max(MaxPowerScale, 1.f)));
		m_KickAnimTime = 0.f;	// his body plays the kick

		if (OnKicked)
		{
			OnKicked(powerScale);
		}
		return true;
	}

	bool PlayerComponent::FakeKick(float powerScale)
	{
		m_KickAnimTime = 0.f;	// his body swings as for the real one
		const BallComponent* ball = FindBallInRange();
		if (ball == nullptr)
		{
			return false;	// nothing at his feet: nobody takes it for a pass
		}
		SoundEvents::Post(SoundEvent::Touch, ball->GetCenter(), 0.2f);	// the foot brushing over the ball
		if (OnFaked)
		{
			const XMFLOAT3 direction = GetKickDirection();
			const float speed = GetKickSpeed(powerScale);
			OnFaked({ direction.x * speed, direction.y * speed, direction.z * speed });
		}
		return true;
	}

	bool PlayerComponent::PredictKick(float powerScale, std::vector<XMFLOAT3>& outPath, XMFLOAT3& outTarget) const
	{
		outPath.clear();
		const BallComponent* ball = FindBallInRange();
		if (ball == nullptr)
		{
			return false;
		}

		const XMFLOAT3 direction = GetKickDirection();
		const float speed = GetKickSpeed(powerScale);
		XMFLOAT3 position = ball->GetCenter();
		XMFLOAT3 velocity = { direction.x * speed, direction.y * speed, direction.z * speed };
		if (direction.z < 0.001f)
		{
			position.z = ball->GetRestHeight();
			velocity.z = 0.f;
		}
		outPath.push_back(position);

		BallComponent::Bend bend = PassBend;
		const int maxSteps = (int)(kPredictMaxTime / kPredictStep);
		for (int step = 1; step <= maxSteps; ++step)
		{
			ball->SimulateStep(position, velocity, kPredictStep, &bend);
			if (step % kStepsPerPathPoint == 0)
			{
				outPath.push_back(position);
			}
			const bool resting = velocity.x == 0.f && velocity.y == 0.f && velocity.z == 0.f;
			const bool rollingSlowly = velocity.z == 0.f && position.z <= ball->GetRestHeight() + 0.01f && std::hypot(velocity.x, velocity.y) < 20.f;
			if (resting || rollingSlowly)
			{
				break;
			}
		}

		outTarget = position;
		const XMFLOAT3& last = outPath.back();
		if (last.x != position.x || last.y != position.y || last.z != position.z)
		{
			outPath.push_back(position);
		}
		return true;
	}
}
