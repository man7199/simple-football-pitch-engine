#pragma once

#include "core/JsonFwd.h"
#include "scene/Component.h"

#include <DirectXMath.h>
#include <memory>

namespace ge
{
	/**
	 * A football: its size, and in play mode its flight, bounce and roll over the grass.
	 *
	 * The engine has no physics library, so the ball moves itself: gravity, a bounce off the pitch
	 * (ground at z = 0, the ball's centre one radius above it), and rolling resistance. The numbers and
	 * rules are those of the UE project's UGrassRollingResistanceComponent, which replaced Chaos'
	 * behaviour on the grass there anyway:
	 *
	 *   Rolling   the grass takes pace off at (RollingDeceleration + SpeedDrag * speed) * GrassFactor,
	 *             a constant part plus a part that grows with speed. Under StopSpeed the ball stops.
	 *   Bounce    landing faster than MaxHopSpeed, it comes back up with BounceRestitution of that speed
	 *             and keeps BounceGrip of its pace. A rebound too small to clear the grass is held down:
	 *             it just rolls on.
	 *
	 * Ball, bots and player share no physics either: the drill decides who has the ball by distance,
	 * as in UE (the bots' capsules ignored the ball there too). The player can knock the ball along by
	 * walking into it (PlayerComponent).
	 *
	 * The aim marker's prediction (PlayerComponent::PredictKick) steps the same rules, so where the
	 * ring is drawn is where the ball stops.
	 */
	class BallComponent final : public Component
	{
	public:
		const char* GetTypeName() const override { return "Ball"; }
		std::unique_ptr<Component> Clone() const override { return std::make_unique<BallComponent>(*this); }

		/** Scales the ball's mesh part to Radius. */
		void OnValidate() override;
		void Save(Json& out, const SerializationContext& context) const override;
		void Load(const Json& in, const SerializationContext& context) override;

		void OnBeginPlay() override;
		/** Play mode only: moves the ball and turns it as it rolls. */
		void Update(float deltaSeconds) override;

		/** Side spin (an engine addition): the ball turns by Angle in all, evenly over the next Length of its way. */
		struct Bend
		{
			float Angle = 0.f;		// radians, to the right (as yaw grows)
			float Length = 0.f;		// cm
		};

		// ---- Play mode (UGrassRollingResistanceComponent's API) ----

		/** Ground pass: flat along the grass at that velocity (its z is dropped), straight on. */
		void LaunchAlongGround(const DirectX::XMFLOAT3& velocity);
		/** Any other kick: a chip or a shot, with this velocity. */
		void Launch(const DirectX::XMFLOAT3& velocity);
		/** Side spin for the ball just launched (the player's curved pass). */
		void SetBend(const Bend& bend) { m_Bend = bend; }
		/** No more movement (a bot or the player has it). */
		void Stop() { Velocity = { 0.f, 0.f, 0.f }; m_Bend = Bend(); }

		/** Puts the ball's centre at a point instantly, without the jump showing as spin. */
		void TeleportTo(const DirectX::XMFLOAT3& center);

		/** Distance a ball rolling at fromSpeed covers until it is down to toSpeed (cm, cm/s). */
		float GetRollDistance(float fromSpeed, float toSpeed) const;
		/** Seconds a ball rolling at fromSpeed takes to slow down to toSpeed. */
		float GetRollTime(float fromSpeed, float toSpeed) const;
		/** The speed left after rolling distance cm from fromSpeed (0 if it stops before). */
		float GetSpeedAfter(float fromSpeed, float distance) const;
		/** Grass deceleration at that rolling speed, cm/s^2. */
		float GetDecelerationAt(float speed) const;

		/** The radius as drawn (Radius times the object's scale), cm. */
		float GetWorldRadius() const;
		/** Height of the centre when the ball lies on the pitch. */
		float GetRestHeight() const { return GetWorldRadius(); }
		float GetGroundClearance() const override { return Radius; }
		DirectX::XMFLOAT3 GetCenter() const;

		/**
		 * One step of flight, bounce and roll for a ball at position with velocity, using this ball's
		 * settings, and of its side spin, if it has any. Update runs it on the ball; the kick
		 * prediction runs it on a copy.
		 */
		void SimulateStep(DirectX::XMFLOAT3& position, DirectX::XMFLOAT3& velocity, float deltaSeconds, Bend* bend = nullptr) const;

		// ---- Settings ----
		float Radius = 11.f;							// cm; a size 5 match ball is 68-70 cm round
		float Mass = 0.43f;								// kg; FIFA allows 410-450 g

		// Grass (UGrassRollingResistanceComponent's defaults)
		float RollingDeceleration = 120.f;				// cm/s^2, the constant part
		float SpeedDrag = 0.3f;							// 1/s, the part that grows with speed
		float GrassFactor = 1.f;						// UE: BladeHeight / 3.5 cm; the engine's grass is 3.5 cm
		float StopSpeed = 15.f;							// cm/s
		float BounceRestitution = 0.58f;
		float BounceGrip = 0.85f;
		float MaxHopSpeed = 150.f;						// cm/s; smaller rebounds are held on the grass
		float Gravity = 980.f;							// cm/s^2

		// ---- State ----
		DirectX::XMFLOAT3 Velocity = { 0.f, 0.f, 0.f };	// cm/s

	private:
		/** Turns the ball by how far its centre moved along the ground (rolling without slipping). */
		void RollBy(const DirectX::XMFLOAT3& from, const DirectX::XMFLOAT3& to);

		Bend m_Bend;
		DirectX::XMFLOAT3 m_LastPosition = { 0.f, 0.f, 0.f };
		bool m_HasLastPosition = false;
	};
}
