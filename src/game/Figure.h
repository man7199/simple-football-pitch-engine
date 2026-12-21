#pragma once

#include <DirectXMath.h>

namespace ge
{
	struct FigureSkin;
	class GpuDevice;
	class MeshLibrary;
	class MeshRenderer;

	/**
	 * The players' bodies: a figure of 15 simple parts (capsules, a sphere, boxes) with hips, knees,
	 * shoulders and elbows, posed in code. Each limb is its own rigid part, placed every frame by
	 * forward kinematics (each joint's position follows from the one above it and the angle between
	 * them). That is enough for a readable run, which is what this is for. An imported player model
	 * (FigureSkin) can stand in for the parts: it is skinned to them, so the same code poses it.
	 *
	 * Facing +X, feet at z = 0, 1.8 m tall. Angles are degrees; a positive thigh or shoulder angle
	 * swings the limb forward, a knee bends the shin back, an elbow bends the forearm forward.
	 */
	namespace figure
	{
		/**
		 * Body measurements, cm. The defaults are the code-built figure's; a player model brings its own
		 * (FigureSkin), so its joints and the figure's are in the same places.
		 */
		struct Proportions
		{
			float HipZ = 92.f;
			float HipSpacing = 9.5f;
			float ThighLength = 43.f;
			float ShinLength = 42.f;			// ankle at 7 cm: the boot is under it
			float ShoulderZ = 143.f;
			float ShoulderX = 0.f;				// forward of the hips (a model's shoulders can be a little ahead or behind)
			float ShoulderSpacing = 21.f;
			float UpperArmLength = 28.f;
			float ForearmLength = 27.f;			// with the hand
			float TorsoZ = 122.f;
			float NeckZ = 153.f;
			float HeadZ = 166.f;
			float HeadRadius = 11.f;
		};

		/** The figure's parts, in the order Build makes them. A player model's bones are the same list. */
		enum PartIndex : int
		{
			kPelvisPart, kTorsoPart, kNeckPart, kHeadPart, kVisorPart,
			kUpperArmL, kForearmL, kThighL, kShinL, kFootL,
			kUpperArmR, kForearmR, kThighR, kShinR, kFootR,
			kPartCount
		};
		const char* GetPartName(int index);

		/** Where one part is: as MeshPart's Offset (cm) and Rotation (degrees about X, then Y, then Z). */
		struct PartFrame
		{
			DirectX::XMFLOAT3 Offset = {};
			DirectX::XMFLOAT3 Rotation = {};
		};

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

		/** Every part for the pose (forward kinematics), with those measurements. No renderer needed. */
		void ComputeFrames(const Pose& pose, const Proportions& body, PartFrame frames[kPartCount]);

		/** The limb meshes (once, at start-up). */
		void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes);

		/** Replaces the renderer's parts with the figure, standing. Colours: grey (the Bot paints the kit). */
		void Build(MeshRenderer& renderer, const MeshLibrary& meshes);
		/** The renderer holds a figure (its parts can be posed). */
		bool Has(const MeshRenderer& renderer);

		/**
		 * Places every part for the pose (forward kinematics). With a player model (SetSkin) the parts
		 * are hidden and the model is bent to follow them instead.
		 */
		void Apply(MeshRenderer& renderer, const Pose& pose);

		/** How a figure is shown from inside it (the player's own body, in first person). */
		struct ViewOptions
		{
			bool HideHead = false;		// no head, neck or visor (the camera is in it)
			float Back = 0.f;			// cm the whole body is moved back (so the feet show below the eyes)
		};
		void Apply(MeshRenderer& renderer, const Pose& pose, const ViewOptions& options);

		/**
		 * The player model every figure wears, or null for the code-built parts. The skin must outlive
		 * its use (the game keeps it until shut-down). Its measurements become the figure's.
		 */
		void SetSkin(const FigureSkin* skin);
		const FigureSkin* GetSkin();
		/** The measurements in use: the player model's, or the defaults. */
		const Proportions& GetProportions();
		/**
		 * Puts the player model on (or takes it off) a figure that is not being animated (the editor):
		 * standing, without moving the parts, which are saved with the scene.
		 */
		void RefreshSkin(MeshRenderer& renderer);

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
		/**   HandsUp: both arms up above the head, a little apart: "pass it here" */
		void BlendHandsUp(Pose& pose, float amount);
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
