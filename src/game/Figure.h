#pragma once

namespace ge
{
	class GpuDevice;
	class MeshLibrary;
	class MeshRenderer;

	/**
	 * The players' bodies: a figure of 15 simple parts (capsules, a sphere, boxes) with hips, knees,
	 * shoulders and elbows, posed in code. Not a skinned mesh: each limb is its own rigid part, placed
	 * every frame by forward kinematics (each joint's position follows from the one above it and the
	 * angle between them). That is enough for a readable run, which is what this is for.
	 *
	 * Facing +X, feet at z = 0, 1.8 m tall. Angles are degrees; a positive thigh or shoulder angle
	 * swings the limb forward, a knee bends the shin back, an elbow bends the forearm forward.
	 */
	namespace figure
	{
		/** One frame's joint angles. */
		struct Pose
		{
			float LeftThigh = 0.f;
			float LeftKnee = 0.f;
			float RightThigh = 0.f;
			float RightKnee = 0.f;
			float LeftShoulder = 0.f;
			float LeftElbow = 10.f;
			float RightShoulder = 0.f;
			float RightElbow = 10.f;
			float LeftArmOut = 0.f;		// the upper arm raised out to the side (on top of its slight spread)
			float RightArmOut = 0.f;
			float LeftForearmIn = 0.f;	// the forearm turned in across the body (folded arms)
			float RightForearmIn = 0.f;
			float Lean = 0.f;		// upper body forward, degrees
			float Bob = 0.f;		// whole body lifted, cm
			float HeadYaw = 0.f;	// degrees the head is turned from the body (+ = towards +Y, the right, like yaw)
		};

		/** The limb meshes (once, at start-up). */
		void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes);

		/** Replaces the renderer's parts with the figure, standing. Colours: grey (the Bot paints the kit). */
		void Build(MeshRenderer& renderer, const MeshLibrary& meshes);
		/** The renderer holds a figure (its parts can be posed). */
		bool Has(const MeshRenderer& renderer);

		/** Places every part for the pose (forward kinematics). */
		void Apply(MeshRenderer& renderer, const Pose& pose);

		/**
		 * The run cycle at phase (radians; one cycle is a left and a right step). amount: 0 standing ..
		 * 1 moving (fades the motion in and out); run: 0 walking .. 1 running (longer swing, higher knees,
		 * bent arms, forward lean).
		 */
		Pose RunCycle(float phase, float amount, float run);

		/**
		 * Blends the arms (and lean) towards one of the held poses, by amount 0..1:
		 *   ShieldArms: both arms out to the sides, a little back, leaning back into the man behind
		 *   FoldedArms: arms crossed over the chest
		 */
		void BlendShieldArms(Pose& pose, float amount);
		void BlendFoldedArms(Pose& pose, float amount);
		/**
		 *   Crouch: a tackle's wind-up. Knees bent, hips down 20 cm, leaning in, arms a little out for balance
		 *   Lunge: the tackle. The right leg reaching out straight for the ball, the left bent behind, low and
		 *          leaning far in
		 */
		void BlendCrouch(Pose& pose, float amount);
		void BlendLunge(Pose& pose, float amount);

		/** Overlays a right-footed pass on the pose, seconds after it started. */
		void AddKick(Pose& pose, float secondsIntoKick);
		constexpr float kKickDuration = 0.5f;
		constexpr float kKickStrikeTime = 0.2f;	// the foot meets the ball

		/** Centimetres covered by one run cycle at that run blend (sets how fast the legs turn over). */
		float GetStrideLength(float run);
	}
}
