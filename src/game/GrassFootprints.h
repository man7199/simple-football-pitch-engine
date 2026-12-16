#pragma once

#include "gpu/ShaderTypes.h"
#include "grass/GrassShared.h"
#include "scene/GameObject.h"

#include <DirectXMath.h>
#include <unordered_map>
#include <vector>

namespace ge
{
	class Scene;

	/**
	 * Turns what the game objects did this frame into marks on the grass memory (GrassStamp):
	 *
	 *   Ball     a capsule from where it was to where it is, while it rolls on the grass (not in the air).
	 *            Press 1, wear by the distance rolled.
	 *   Player,  a footprint every step: a short heel-to-toe capsule, left and right of the path in turn.
	 *   bots     The engine's players have no skeleton, so the steps come from distance walked instead
	 *            of from animated feet (the UE bots had foot interactors on their foot bones).
	 *
	 * Moves of more than 1.5 m in one frame are teleports (a bot put in its new place, the ball brought
	 * back) and leave no mark. Play mode only; the editor moving things around leaves the grass alone.
	 */
	class GrassFootprints
	{
	public:
		struct Settings
		{
			float WearPerMetre = 0.4f;		// ball
			float FootprintWear = 0.03f;	// per step
			float GrassHeight = 4.f;		// cm; a ball higher than this above the ground does not touch the grass
		};

		/** Appends this frame's stamps (at most GRASS_MAX_STAMPS in total) to out. */
		void Collect(const Scene& scene, float deltaSeconds, const Settings& settings, std::vector<shader::GrassStamp>& out);

		/** Forgets every object's last position (play starts or stops). */
		void Reset() { m_Tracked.clear(); }

		static constexpr float kStepLength = 80.f;		// cm between two footprints of the same walker
		static constexpr float kFootSpacing = 11.f;		// cm from the path to each foot
		static constexpr float kTeleportDistance = 150.f;

	private:
		struct Tracked
		{
			DirectX::XMFLOAT3 Last = { 0.f, 0.f, 0.f };
			float SinceStep = 0.f;		// cm walked since the last footprint
			bool LeftFoot = false;
			bool Seen = false;			// touched this frame (objects that vanish are dropped)
		};

		void StampFootsteps(GameObject::Id id, const DirectX::XMFLOAT3& position, bool onGround, float deltaSeconds,
			const Settings& settings, std::vector<shader::GrassStamp>& out);

		std::unordered_map<GameObject::Id, Tracked> m_Tracked;
	};
}
