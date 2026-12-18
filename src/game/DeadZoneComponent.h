#pragma once

#include "core/JsonFwd.h"
#include "scene/Component.h"

#include <DirectXMath.h>
#include <memory>

namespace ge
{
	/**
	 * The dead zone of the ENDLESS mode: a line across the pitch that follows the player at a constant
	 * speed. Everything behind it is dead (the grass withers there), and the run ends the moment the
	 * player touches it. It never speeds up: the pressure comes from passing and moving at the same time.
	 *
	 * Put one in the scene (GameObject > Dead Zone) and set it in the Game Manager's Dead zone slot
	 * (creating one fills an empty slot). Its settings are edited in the Inspector. In edit mode the
	 * object only shows its wall; the Game Manager places and moves it when an ENDLESS run starts.
	 *
	 * The zone is a half-plane: a point p is inside when dot(p, Direction) < the zone's front, measured
	 * along the run direction from the run's origin.
	 */
	class DeadZoneComponent final : public Component
	{
	public:
		const char* GetTypeName() const override { return "Dead Zone"; }
		std::unique_ptr<Component> Clone() const override { return std::make_unique<DeadZoneComponent>(*this); }

		/** Sizes the wall mesh to WallWidth / WallHeight. */
		void OnValidate() override;
		void Save(Json& out, const SerializationContext& context) const override;
		void Load(const Json& in, const SerializationContext& context) override;
		void OnBeginPlay() override { m_Running = false; }

		// ---- Settings ----
		float Speed = 150.f;			// cm/s, constant for the whole run (a jog is about 300)
		float StartDistance = 2000.f;	// cm behind the player when a run starts
		float WallHeight = 120.f;		// cm; the red wall that marks the front
		float WallWidth = 30000.f;		// cm across the run direction

		// ---- A run (play mode; the Game Manager drives it) ----

		/** Starts a run: the zone's front is startFront cm along direction from origin (negative = behind it). */
		void BeginRun(const DirectX::XMFLOAT2& origin, const DirectX::XMFLOAT2& direction, float startFront);
		/** Moves the front forward by Speed * deltaSeconds. */
		void Advance(float deltaSeconds);
		void StopRun() { m_Running = false; }
		bool IsRunning() const { return m_Running; }

		/** How far p is in front of the zone, cm. 0 or less: p is inside. */
		float GetGap(const DirectX::XMFLOAT2& p) const;
		/** Unit run direction: the way the zone moves. */
		const DirectX::XMFLOAT2& GetDirection() const { return m_Direction; }
		/** The front as a plane in world space: points with dot(p, GetDirection()) < this are dead. */
		float GetPlaneDistance() const;

	private:
		/** Puts the object (its wall) on the front line, facing the run direction. */
		void PlaceWall();

		DirectX::XMFLOAT2 m_Origin = { 0.f, 0.f };
		DirectX::XMFLOAT2 m_Direction = { 1.f, 0.f };
		float m_Front = 0.f;
		bool m_Running = false;
	};
}
