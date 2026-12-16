#pragma once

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
		void Save(JsonValue& out, const SerializationContext& context) const override;
		void Load(const JsonValue& in, const SerializationContext& context) override;

		// ---- Movement, driven by the Game Manager in play mode (AFootballBot's API) ----

		/** Puts the bot on that ground spot instantly, turned towards lookAt, and stops it. */
		void PlaceAt(const DirectX::XMFLOAT2& ground, const DirectX::XMFLOAT2& lookAt);
		/** Walks towards target at up to speed (cm/s), easing off on the last 80 cm and stopping within 25. */
		void MoveToward(const DirectX::XMFLOAT2& target, float speed);
		void StopMoving() { m_HasMoveTarget = false; }
		/** What the bot turns to watch while standing (normally the ball). */
		void SetFaceTarget(const DirectX::XMFLOAT2& target) { m_FaceTarget = target; m_HasFaceTarget = true; }
		/** Where the head looks (it turns towards it, within kMaxHeadYaw of the body). */
		void SetLookTarget(const DirectX::XMFLOAT2& target) { m_LookTarget = target; m_HasLookTarget = true; }

		/** Where the eyes are and which way they look (degrees, 0 = +X): what the AI's vision cone starts from. */
		DirectX::XMFLOAT3 GetEyePosition() const;
		float GetLookYaw() const;
		DirectX::XMFLOAT2 GetVelocity() const { return m_Velocity; }

		// ---- The mind (play mode) ----
		ai::Agent& GetAgent() { return m_Agent; }
		const ai::Agent* GetAiAgent() const override { return &m_Agent; }

		/** Moves and turns like UE's character movement with AFootballBot's settings, then poses the figure. */
		void Update(float deltaSeconds) override;

		/** The pose the AI wants this frame: 0 none, 1 shielding, 2 arms folded, 3 crouch, 4 lunge (football::HeldPose). */
		void SetHeldPose(int pose) { m_HeldPose = pose; }
		int GetHeldPose() const { return m_HeldPose; }

		/** Where it is in a tackle (football::TacklePhase), for the referee. Kept until changed. */
		void SetTacklePhase(int phase) { m_TacklePhase = phase; }
		int GetTacklePhase() const { return m_TacklePhase; }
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
		static constexpr float kHeadTurnRate = 420.f;			// degrees/s: a quick glance
		static constexpr float kEyeHeight = 166.f;				// cm
		static constexpr float kCapsuleRadius = 34.f;			// cm: the body seen from above, as UE's default capsule; the player cannot walk into it

	private:
		bool m_HasMoveTarget = false;
		bool m_HasFaceTarget = false;
		DirectX::XMFLOAT2 m_MoveTarget = { 0.f, 0.f };
		DirectX::XMFLOAT2 m_FaceTarget = { 0.f, 0.f };
		DirectX::XMFLOAT2 m_Velocity = { 0.f, 0.f };
		float m_MaxSpeed = 0.f;
		bool m_HasLookTarget = false;
		DirectX::XMFLOAT2 m_LookTarget = { 0.f, 0.f };
		float m_HeadYaw = 0.f;		// degrees, relative to the body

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
	};
}
