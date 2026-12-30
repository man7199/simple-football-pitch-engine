#pragma once

#include "game/BallComponent.h"
#include "scene/Component.h"
#include "scene/GameObject.h"

#include <DirectXMath.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace ge
{
	/**
	 * The person playing, in first person: the engine version of the UE project's player character
	 * with its UBallKickComponent and UScanLookComponent. The Game Manager spawns one when the game
	 * starts; there is nothing to place in the editor.
	 *
	 *   Mouse          look (no button to hold: the mouse is captured while playing)
	 *   W A S D        walk (UE's character movement: 600 cm/s, 2048 cm/s^2 to start and to stop)
	 *   Space          dash, with the ball at his feet: a second at double speed in the W A S D
	 *                  direction, the ball staying with him
	 *   Q / E          glance left / right (the scan): only the view turns, the player does not
	 *   Left mouse     hold to build power, release to kick. Looking level or down plays it along
	 *                  the ground; looking up lifts it by that angle.
	 *   Right mouse    while building power: no kick after all, a fake pass. His leg swings, the ball
	 *                  stays; opponents who see it may take it for the pass (FakePassSettings)
	 *
	 * Walking into a loose ball knocks it on (dribbling in free play). The player cannot walk through the
	 * bots: he is pushed out of them and loses the speed into them (ResolveBotCollisions). The object's
	 * transform is the player's feet; the camera is put at GetEyePosition() by the editor.
	 *
	 * His body, only to be seen: when the object has a figure (the Game Manager gives him one, Player
	 * body), it runs with his steps and kicks. In first person it has no head and stands BodyBack
	 * behind the eyes, so looking down shows the legs and feet; with the free camera all of him.
	 */
	class PlayerComponent final : public Component
	{
	public:
		const char* GetTypeName() const override { return "Player"; }
		std::unique_ptr<Component> Clone() const override { return std::make_unique<PlayerComponent>(*this); }

		void OnBeginPlay() override;
		/** Play mode only: look, move, scan, kick, from Input::Get(). */
		void Update(float deltaSeconds) override;

		// ---- View ----
		DirectX::XMFLOAT3 GetEyePosition() const;
		DirectX::XMFLOAT2 GetGroundPosition() const;
		/** Where the body faces (radians around +Z). Movement and the held ball follow it. */
		float GetYaw() const { return m_Yaw; }
		/** Up is positive, radians. */
		float GetPitch() const { return m_Pitch; }
		/** The scan glance on top of the yaw, radians (left negative). */
		float GetScanYaw() const;
		/** Degrees he sees more across the screen than the camera shows by itself (RunBoosts::View and ScanView). */
		float GetWiderView() const;
		void SetView(float yawRadians, float pitchRadians);
		DirectX::XMFLOAT3 GetVelocity() const { return m_Velocity; }

		/** Puts the player on a ground spot, standing still. */
		void PlaceAt(const DirectX::XMFLOAT2& ground);

		// ---- Kick (UBallKickComponent) ----
		bool IsCharging() const { return m_Charging; }
		/** Seconds since he started charging this kick (it goes on past full power); below 0: he is not. */
		float GetChargingFor() const { return m_Charging ? m_ChargeHeld : -1.f; }
		/** How far the power bar is filled, 0 to 1. */
		float GetChargeFraction() const;
		/** 1 at a tap, MaxPowerScale at full charge. */
		float GetPowerScale() const;
		/** How fast the ball leaves his foot at that power, cm/s. */
		float GetKickSpeed(float powerScale) const { return KickSpeed * Boosts.Kick * std::max(powerScale, 0.f); }
		/** The kick key is ignored until it has been let go (the click that closed a menu). */
		void IgnoreKickUntilReleased();
		/** Kicks the ball if it is in range. False if it is not. */
		bool Kick(float powerScale);
		/** Swings his leg for a kick at that power and leaves the ball where it is. False without a ball in range. */
		bool FakeKick(float powerScale);
		/** The ball if it is within KickRange, else null. */
		BallComponent* FindBallInRange() const;
		/** Where the next kick goes: the view's yaw (with the scan) and an elevation from the pitch. */
		DirectX::XMFLOAT3 GetKickDirection() const;
		/**
		 * Steps the ball's own physics forward from a kick at that power (with PassBend): path points
		 * every 0.2 s and where it stops. False when there is no ball in range (the HUD draws no marker then).
		 */
		bool PredictKick(float powerScale, std::vector<DirectX::XMFLOAT3>& outPath, DirectX::XMFLOAT3& outTarget) const;

		// ---- Body (only seen) ----
		/** Set every frame by the game: the camera is his eyes (true) or the free camera (false). */
		bool FirstPerson = true;
		float BodyBack = 15.f;					// cm the body stands behind the eyes in first person

		/** Called after every kick with its power (1 = base). The Game Manager counts passes with it. */
		std::function<void(float)> OnKicked;
		/** Called after a fake kick with the velocity the ball would have had. The Game Manager tells the opponents. */
		std::function<void(const DirectX::XMFLOAT3&)> OnFaked;

		// ---- Dash ----
		/** Set every frame by the Game Manager: only with the ball at his feet (a dash ends when he loses it). */
		bool CanDash = false;
		bool IsDashing() const { return m_DashTimeLeft > 0.f; }
		/** The first DashInvulnerableTime of a dash: a tackle that reaches him then misses (a dodge's i-frames). */
		bool IsInvulnerable() const { return m_DashTimeLeft > 0.f && m_DashTimeLeft > DashTime - DashInvulnerableTime; }
		/** Shakes the view for a moment (a tackle landing on him), strength 0..1. */
		void Shake(float strength) { m_ShakeStrength = std::max(m_ShakeStrength, strength); m_ShakeTime = 0.f; }

		// ---- Upgrades (football::RunUpgrades), set every frame by the Game Manager ----
		/** What he has got better at in this run, on top of the settings below. */
		struct RunBoosts
		{
			float Run = 1.f;					// x MaxWalkSpeed
			float Kick = 1.f;					// x KickSpeed
			float Charge = 1.f;					// x ChargeTime
			float ScanSpeed = 1.f;				// x ScanSpeed
			float ScanAngle = 0.f;				// degrees on top of ScanAngle
			float View = 0.f;					// degrees across the screen on top of the camera's
			float ScanView = 0.f;				// ... and more of them the further his head is turned (Q / E)
		};
		RunBoosts Boosts;
		/** The curved pass: how a kick bends if he plays it now (none without that upgrade). */
		BallComponent::Bend PassBend;

		// ---- Settings (UE defaults) ----
		GameObject::Id Ball = GameObject::kInvalidId;

		// Character movement
		float MaxWalkSpeed = 600.f;				// cm/s
		float MaxAcceleration = 2048.f;			// cm/s^2
		float BrakingDeceleration = 2048.f;		// cm/s^2
		float GroundFriction = 8.f;
		float BrakingFrictionFactor = 2.f;
		float AirControl = 0.05f;
		float Gravity = 980.f;
		float CapsuleRadius = 34.f;				// cm; the bots are as wide (BotComponent::kCapsuleRadius)
		float CapsuleHeight = 192.f;
		float EyeHeight = 165.f;				// cm above the feet
		DirectX::XMFLOAT2 AreaHalfSize = { 5550.f, 3700.f };	// cm; the pitch and a little more
		bool ClampToArea = true;				// off in ENDLESS: the field never ends
		// ENDLESS between stands: kept between their fronts (set by the Game Manager).
		bool ClampToCorridor = false;
		DirectX::XMFLOAT2 CorridorSide = { 0.f, 1.f };	// unit, across the corridor
		float CorridorCentre = 0.f;						// along CorridorSide
		float CorridorHalfWidth = 0.f;					// to the face of the barriers
		float DribbleRestitution = 0.35f;		// how lively the ball leaves a player walking into it
		bool KnocksBall = true;					// off while the Game Manager holds the ball at his feet

		// Dash (Space, with the ball); set by the Game Manager, whose settings are the saved ones
		float DashSpeedScale = 2.f;				// x the walk speed
		float DashTime = 1.f;					// seconds at that speed (0: no dash)
		float DashInvulnerableTime = 0.2f;		// seconds at the start of a dash a tackle cannot win the ball (0: off)

		// Look
		float LookSensitivity = 0.0025f;		// radians per mouse count, as the editor camera
		float ScanAngle = 80.f;					// degrees (UScanLookComponent)
		float ScanSpeed = 14.f;

		// Kick (UBallKickComponent)
		float KickSpeed = 1800.f;				// cm/s at a tap
		float ChargeTime = 0.5f;				// seconds to full power
		float MaxPowerScale = 2.f;
		float KickLift = 0.05f;					// extra lift when looking up
		float MaxKickAngle = 55.f;				// degrees
		float KickRange = 160.f;				// cm along the ground

	private:
		void UpdateLook(float deltaSeconds);
		void UpdateMovement(float deltaSeconds);
		void UpdateKick(float deltaSeconds);
		void PushBall();
		/** Out of any bot he walked into, without the speed into it. */
		void ResolveBotCollisions(DirectX::XMFLOAT3& feet);
		/** Poses his figure, if he has one: steps from his speed, the kick. */
		void Animate(float deltaSeconds);
		BallComponent* GetBall() const;
		/** Seconds to full power (ChargeTime, with his boost). */
		float GetChargeTime() const { return std::max(ChargeTime * Boosts.Charge, 0.01f); }

		DirectX::XMFLOAT3 m_Velocity = { 0.f, 0.f, 0.f };
		float m_Yaw = 0.f;
		float m_Pitch = 0.f;
		float m_ScanYawDegrees = 0.f;
		float m_WiderView = 0.f;				// degrees (RunBoosts::View, eased in)
		float m_DashTimeLeft = 0.f;
		float m_ShakeStrength = 0.f;
		float m_ShakeTime = 0.f;

		float m_Charge = 0.f;
		float m_ChargeHeld = 0.f;				// s since the charge started
		bool m_Charging = false;
		// The body's animation
		float m_RunPhase = 0.f;
		float m_RunAmount = 0.f;
		float m_KickAnimTime = -1.f;			// s into the kick (-1: none)
		bool m_KeyWasDown = false;
		bool m_IgnoreUntilReleased = false;
	};
}
