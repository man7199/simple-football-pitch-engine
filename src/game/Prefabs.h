#pragma once

#include "game/BotComponent.h"

#include <DirectXMath.h>

namespace ge
{
	class GameObject;
	class GpuDevice;
	class MeshLibrary;
	class MeshRenderer;
	class Scene;

	/**
	 * Ready-made game objects: one function per kind of object, which creates it and adds its
	 * components. (Unity calls these prefabs; Unreal would use a Blueprint class.) Code for now; once
	 * scenes are saved to files, the same objects can be described in data.
	 */
	namespace prefab
	{
		// Names of mesh parts that components look up (BallComponent, BotComponent).
		inline constexpr const char* kBallPart = "Ball";
		inline constexpr const char* kShirtPart = "Shirt";
		inline constexpr const char* kShortsPart = "Shorts";
		inline constexpr const char* kSeatsPart = "Seats";
		inline constexpr const char* kStandEndsPart = "Ends";	// a stand's side walls (left off in ENDLESS)
		inline constexpr const char* kDeadZoneWallPart = "Wall";

		/** Adds the meshes the prefabs use to the library. Call once while loading. */
		void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes);

		/** A match ball resting on the ground at (x, y). */
		GameObject& CreateFootball(Scene& scene, const MeshLibrary& meshes, const DirectX::XMFLOAT2& groundPosition);

		/**
		 * A 1.8 m player made of capsules and spheres, standing on the ground at (x, y), facing yawDegrees
		 * (0 = +X). Shirt and shorts take the team colours.
		 */
		GameObject& CreateBot(Scene& scene, const MeshLibrary& meshes, const DirectX::XMFLOAT2& groundPosition, float yawDegrees,
			TeamSide side, BotRole role = BotRole::Outfield);

		/**
		 * An empty spectator stand about as long as the pitch (GetStandLength): 25 rows of stepped concrete
		 * terraces with seats, aisles with steps every 20 seats, a front barrier, a back wall, and side
		 * walls (the "Ends" part). groundPosition is the middle of its front edge; it faces yawDegrees
		 * (the seats look that way). Without its Ends, copies put end to end make one endless stand.
		 */
		GameObject& CreateStand(Scene& scene, const MeshLibrary& meshes, const DirectX::XMFLOAT2& groundPosition, float yawDegrees,
			const DirectX::XMFLOAT3& seatColor);

		/** cm along a stand, end to end. */
		float GetStandLength();
		/** Gives a stand saved before the ends were their own part its side walls back. */
		void AddStandEnds(MeshRenderer& renderer, const MeshLibrary& meshes);

		/** The two stands along the touchlines, home colours on one side and away colours on the other. */
		void CreateStadiumStands(Scene& scene, const MeshLibrary& meshes, float pitchWidth);

		/**
		 * An object with a GameManagerComponent. Its slots are filled with what the scene already has:
		 * the first football, an away (blue) outfield bot as the friendly template and a home (red) one as
		 * the enemy template - ScanPass's colours: team-mates blue, opponents red. Any other bot when there
		 * is no such one.
		 */
		GameObject& CreateGameManager(Scene& scene);

		/** An object with an AiManagerComponent: how the bots think (the Game Manager uses the first one). */
		GameObject& CreateAiManager(Scene& scene);

		/**
		 * The ENDLESS mode's dead zone: a DeadZoneComponent and its red wall, standing at (x, y) across the
		 * +X direction. The Game Manager moves it during a run.
		 */
		GameObject& CreateDeadZone(Scene& scene, const MeshLibrary& meshes, const DirectX::XMFLOAT2& groundPosition);
	}
}
