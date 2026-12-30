#pragma once

#include "core/JsonFwd.h"
#include "ai/Agent.h"
#include "scene/Component.h"

#include <DirectXMath.h>
#include <cstdint>
#include <memory>

namespace ge
{
	enum class TeamSide : uint8_t
	{
		Home,
		Away
	};

	enum class BotRole : uint8_t
	{
		Outfield,
		Goalkeeper
	};

	/**
	 * A computer-controlled player: its body (moving, turning, the head looking around) and its mind (an
	 * ai::Agent: behaviour tree, blackboard, senses). Paints the kit: home red, away blue, goalkeepers in
	 * their own colours.
	 *
	 * In play mode the Game Manager gives each bot a tree (game/FootballAi) and has it think every frame;
	 * the decisions come back as MoveToward / SetFaceTarget / SetLookTarget. The head turns on its own,
	 * faster than the body, up to kMaxHeadYaw either side: a defender can glance over his shoulder at the
	 * man behind him without turning away from the ball for long, and what he sees follows his head.
	 *
	 * When its MeshRenderer is a figure (game/Figure.h), the bot also poses it every frame: a run cycle
	 * that follows its speed, the head turned the way it looks, and a kick when it passes.
	 */
	class BotComponent final : public Component, public ai::AgentOwner
	{
	public:
		const char* GetTypeName() const override { return "Bot"; }
		std::unique_ptr<Component> Clone() const override { return std::make_unique<BotComponent>(*this); }

		/** Repaints the MeshRenderer's shirt and shorts for the team and role. */
		void OnValidate() override;
		void Save(Json& out, const SerializationContext& context) const override;
		void Load(const Json& in, const SerializationContext& context) override;

		// ---- Movement, driven by the Game Manager in play mode (AFootballBot's API) ----

		/** Puts the bot on that ground spot instantly, turned towards lookAt, and stops it. */
		void PlaceAt(const DirectX::XMFLOAT2& ground, const DirectX::XMFLOAT2& lookAt);
		/**
		 * Walks towards target at up to speed (cm/s), easing off on the last 80 cm and stopping within 25.
		 * brakeInTime: never faster than what still stops within 25 cm of it (slowing at 80% of
		 * kMaxAcceleration), so from a sprint it starts slowing further out and does not run past it.
		 * slowFrom > 25 cm: also starts slowing at least that far out, evenly (as if braking from there).
		 */
		void MoveToward(const DirectX::XMFLOAT2& target, float speed, bool brakeInTime = false, float slowFrom = 0.f);
		void StopMoving() { m_HasMoveTarget = false; }
		/** What the bot turns to watch while standing (normally the ball). */
		void SetFaceTarget(const DirectX::XMFLOAT2& target) { m_FaceTarget = target; m_HasFaceTarget = true; }
		/** Also turned to the face target while he moves: he side-steps and runs backwards (off: he turns the way he runs). */
		void SetFaceWhileMoving(bool face) { m_FaceWhileMoving = face; }
		/** How fast the head turns towards its look target, in degrees/s (the AI Manager's level setting). */
		void SetHeadTurnRate(float degreesPerSecond) { m_HeadTurnRate = degreesPerSecond > 1.f ? degreesPerSecond : 1.f; }
		float GetHeadTurnRate() const { return m_HeadTurnRate; }
		/** Where the head looks (it turns towards it, within kMaxHeadYaw of the body). */
		void SetLookTarget(const DirectX::XMFLOAT2& target) { m_LookTarget = target; m_HasLookTarget = true; }

		/** Where the eyes are and which way they look (degrees, 0 = +X): what the AI's vision cone starts from. */
		DirectX::XMFLOAT3 GetEyePosition() const;
		float GetLookYaw() const;
		DirectX::XMFLOAT2 GetVelocity() const { return m_Velocity; }
		/**
		 * How wide he is to other bots, seen from above: his body, and with his arms out to shield (F1),
		 * his arms too (they ease out with the pose).
		 */
		float GetBlockRadius() const { return kCapsuleRadius + kShieldArmReach * m_ShieldAmount; }
		/**
		 * Pushed out of another bot (GameManagerComponent::SeparateBots): moved by offset, and his speed
		 * into the one he ran into taken away, so he slides round him instead of pressing on.
		 */
		void Nudge(const DirectX::XMFLOAT2& offset);

		// ---- The mind (play mode) ----
		ai::Agent& GetAgent() { return m_Agent; }
		const ai::Agent* GetAiAgent() const override { return &m_Agent; }
		ai::Agent* GetAiAgent() override { return &m_Agent; }

		/** Moves and turns like UE's character movement with AFootballBot's settings, then poses the figure. */
		void Update(float deltaSeconds) override;

		/** The pose the AI wants this frame: 0 none, 1 shielding, 2 arms folded, 3 crouch, 4 lunge, 5 hands up (football::HeldPose). */
		void SetHeldPose(int pose) { m_HeldPose = pose; }
		int GetHeldPose() const { return m_HeldPose; }

		/** Where it is in a tackle (football::TacklePhase), for the referee. Kept until changed. */
		void SetTacklePhase(int phase) { m_TacklePhase = phase; }
		int GetTacklePhase() const { return m_TacklePhase; }
		/** Radians through the run cycle (0 .. 2 pi): a foot lands at 0 and at pi. */
		float GetRunPhase() const { return m_RunPhase; }
		/** This frame, a tackle's lunge: moves at exactly this velocity (no acceleration), facing it. */
		void Lunge(const DirectX::XMFLOAT2& velocity) { m_LungeVelocity = velocity; m_Lunging = true; }

		/** Starts a right-footed pass animation; the foot meets the ball kKickStrikeTime later. */
		void PlayKick() { m_KickTime = 0.f; }
		static constexpr float kKickStrikeTime = 0.2f;			// = figure::kKickStrikeTime

		static const char* ToString(TeamSide side) { return side == TeamSide::Home ? "Home" : "Away"; }
		static const char* ToString(BotRole role) { return role == BotRole::Outfield ? "Outfield" : "Goalkeeper"; }

		TeamSide Side = TeamSide::Home;
		BotRole Role = BotRole::Outfield;
		int ShirtNumber = 7;
		float RunSpeed = 700.f;		// cm/s; a sprinting professional reaches about 900
		float KickStrength = 1.f;	// multiplier for the kick model later

		// AFootballBot's UCharacterMovementComponent settings.
		static constexpr float kMaxAcceleration = 1200.f;		// cm/s^2
		static constexpr float kBrakingDeceleration = 1400.f;	// cm/s^2
		static constexpr float kTurnRate = 540.f;				// degrees/s while walking (orient rotation to movement)
		static constexpr float kFaceTurnSpeed = 6.f;			// RInterpTo speed while standing
		static constexpr float kMaxHeadYaw = 110.f;				// degrees the head turns either side of the body
		static constexpr float kHeadTurnRate = 420.f;			// degrees/s: a quick glance (default; SetHeadTurnRate)
		static constexpr float kEyeHeight = 166.f;				// cm
		static constexpr float kCapsuleRadius = 34.f;			// cm: the body seen from above, as UE's default capsule; the player cannot walk into it
		static constexpr float kShieldArmReach = 26.f;			// cm more, either side, with his arms out to shield

	private:
		bool m_HasMoveTarget = false;
		bool m_HasFaceTarget = false;
		bool m_FaceWhileMoving = false;
		DirectX::XMFLOAT2 m_MoveTarget = { 0.f, 0.f };
		bool m_BrakeInTime = false;
		float m_SlowFrom = 0.f;
		DirectX::XMFLOAT2 m_FaceTarget = { 0.f, 0.f };
		DirectX::XMFLOAT2 m_Velocity = { 0.f, 0.f };
		float m_MaxSpeed = 0.f;
		bool m_HasLookTarget = false;
		DirectX::XMFLOAT2 m_LookTarget = { 0.f, 0.f };
		float m_HeadYaw = 0.f;		// degrees, relative to the body
		float m_HeadTurnRate = kHeadTurnRate;	// degrees/s (SetHeadTurnRate)

		ai::Agent m_Agent;

		// Figure animation (play mode only; see game/Figure.h)
		void Animate(float deltaSeconds);
		float m_RunPhase = 0.f;		// radians through the run cycle
		float m_RunAmount = 0.f;	// 0 standing .. 1 moving, eased
		float m_KickTime = -1.f;	// seconds into the kick, < 0 when not kicking
		int m_HeldPose = 0;
		int m_TacklePhase = 0;
		bool m_Lunging = false;
		DirectX::XMFLOAT2 m_LungeVelocity = { 0.f, 0.f };
		float m_CrouchAmount = 0.f;
		float m_LungeAmount = 0.f;
		float m_ShieldAmount = 0.f;	// 0..1, eased towards the pose the AI asks for
		float m_FoldAmount = 0.f;
		float m_HandsUpAmount = 0.f;
	};
}
