#include "game/Figure.h"

#include "game/Prefabs.h"
#include "gpu/ShaderTypes.h"
#include "render/Mesh.h"
#include "render/MeshLibrary.h"
#include "render/MeshRenderer.h"

#include <DirectXMath.h>
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge::figure
{
	namespace
	{
		// ---- Body measurements, cm ----
		constexpr float kHipZ = 92.f;
		constexpr float kHipSpacing = 9.5f;
		constexpr float kThighLength = 43.f;
		constexpr float kShinLength = 42.f;			// ankle at 7 cm: the boot is under it
		constexpr float kShoulderZ = 143.f;
		constexpr float kShoulderSpacing = 21.f;
		constexpr float kUpperArmLength = 28.f;
		constexpr float kForearmLength = 27.f;		// with the hand
		constexpr float kArmSpread = 8.f;			// degrees the arms hang out from the body
		constexpr float kTorsoZ = 122.f;
		constexpr float kNeckZ = 153.f;
		constexpr float kHeadZ = 166.f;
		constexpr float kHeadRadius = 11.f;

		const XMFLOAT3 kSkin = { 0.50f, 0.30f, 0.19f };
		const XMFLOAT3 kKitGrey = { 0.5f, 0.5f, 0.5f };	// painted over by BotComponent
		const XMFLOAT3 kBootColor = { 0.03f, 0.03f, 0.035f };

		// Part order (Build makes them in this order; Apply finds them by name, so edits cannot break it).
		const char* const kThigh[2] = { "ThighL", "ThighR" };
		const char* const kSock[2] = { "SockL", "SockR" };
		const char* const kBoot[2] = { "BootL", "BootR" };
		const char* const kSleeve[2] = { "SleeveL", "SleeveR" };
		const char* const kForearm[2] = { "ForearmL", "ForearmR" };

		float Lerp(float a, float b, float t) { return a + (b - a) * t; }

		/**
		 * Where a limb hanging straight down points after rolling outwards (about X) and swinging (about
		 * Y), with the same rotations as MeshRenderer::GetPartMatrix, so the part and the joint chain agree.
		 */
		XMFLOAT3 LimbDirection(float rollDegrees, float swingDegrees)
		{
			const XMMATRIX rotation = XMMatrixRotationX(XMConvertToRadians(rollDegrees)) * XMMatrixRotationY(XMConvertToRadians(-swingDegrees));
			XMFLOAT3 direction;
			XMStoreFloat3(&direction, XMVector3TransformNormal(XMVectorSet(0.f, 0.f, -1.f, 0.f), rotation));
			return direction;
		}

		XMFLOAT3 Along(const XMFLOAT3& from, const XMFLOAT3& direction, float distance)
		{
			return { from.x + direction.x * distance, from.y + direction.y * distance, from.z + direction.z * distance };
		}

		/** A limb part between a joint and the next: centred halfway, turned the same way. */
		void PlaceLimb(MeshPart* part, const XMFLOAT3& joint, float roll, float swing, float length)
		{
			if (part == nullptr)
			{
				return;
			}
			part->Offset = Along(joint, LimbDirection(roll, swing), 0.5f * length);
			part->Rotation = { roll, -swing, 0.f };
		}

		MeshPart Part(const char* name, const Mesh* mesh, const XMFLOAT3& scale, const XMFLOAT3& color, float gloss)
		{
			MeshPart part;
			part.Name = name;
			part.Geometry = mesh;
			part.Scale = scale;
			part.Color = color;
			part.Material = OBJECT_MATERIAL_PLAIN;
			part.Gloss = gloss;
			return part;
		}
	}

	void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes)
	{
		// Each limb slightly longer than its bone, so the rounded ends overlap at the joints.
		meshes.Add(device, "FigThigh", MeshBuilder::Capsule(7.5f, kThighLength + 7.f, 14, 4));
		meshes.Add(device, "FigShin", MeshBuilder::Capsule(5.8f, kShinLength + 5.f, 12, 4));
		meshes.Add(device, "FigUpperArm", MeshBuilder::Capsule(5.f, kUpperArmLength + 6.f, 12, 4));
		meshes.Add(device, "FigForearm", MeshBuilder::Capsule(4.2f, kForearmLength + 4.f, 12, 4));
		meshes.Add(device, "FigTorso", MeshBuilder::Capsule(16.f, 56.f, 20, 6));
		meshes.Add(device, "FigPelvis", MeshBuilder::Capsule(13.f, 30.f, 16, 5));
		meshes.Add(device, "FigNeck", MeshBuilder::Capsule(5.f, 14.f, 10, 3));
	}

	void Build(MeshRenderer& renderer, const MeshLibrary& meshes)
	{
		const Mesh* box = meshes.Get(MeshLibrary::kBox);
		const Mesh* sphere = meshes.Get(MeshLibrary::kSphere);
		const XMFLOAT3 one = { 1.f, 1.f, 1.f };

		renderer.Parts.clear();
		// Body: chest flattened front to back and wider than deep, hips a little wider than they are deep.
		renderer.Parts.push_back(Part(prefab::kShirtPart, meshes.Get("FigTorso"), { 0.65f, 1.12f, 1.f }, kKitGrey, 0.15f));
		renderer.Parts.push_back(Part(prefab::kShortsPart, meshes.Get("FigPelvis"), { 0.8f, 1.15f, 1.f }, kKitGrey, 0.1f));
		renderer.Parts.push_back(Part("Neck", meshes.Get("FigNeck"), one, kSkin, 0.25f));
		renderer.Parts.push_back(Part("Head", sphere, { kHeadRadius, kHeadRadius * 0.95f, kHeadRadius * 1.08f }, kSkin, 0.25f));
		// A dark visor across the face shows which way the player is looking.
		renderer.Parts.push_back(Part("Visor", box, { 2.5f, 7.f, 1.8f }, { 0.02f, 0.02f, 0.025f }, 0.8f));
		for (int side = 0; side < 2; ++side)
		{
			renderer.Parts.push_back(Part(kSleeve[side], meshes.Get("FigUpperArm"), one, kKitGrey, 0.15f));
			renderer.Parts.push_back(Part(kForearm[side], meshes.Get("FigForearm"), one, kSkin, 0.25f));
			renderer.Parts.push_back(Part(kThigh[side], meshes.Get("FigThigh"), one, kSkin, 0.25f));
			renderer.Parts.push_back(Part(kSock[side], meshes.Get("FigShin"), one, kKitGrey, 0.1f));
			renderer.Parts.push_back(Part(kBoot[side], box, { 11.f, 4.5f, 4.f }, kBootColor, 0.6f));
		}
		Apply(renderer, Pose());
	}

	bool Has(const MeshRenderer& renderer)
	{
		for (const MeshPart& part : renderer.Parts)
		{
			if (part.Name == kThigh[0])
			{
				return true;
			}
		}
		return false;
	}

	void Apply(MeshRenderer& renderer, const Pose& pose)
	{
		const float hipZ = kHipZ + pose.Bob;

		// ---- Legs: hip -> knee -> ankle ----
		const float thighs[2] = { pose.LeftThigh, pose.RightThigh };
		const float knees[2] = { pose.LeftKnee, pose.RightKnee };
		for (int side = 0; side < 2; ++side)
		{
			const float y = side == 0 ? -kHipSpacing : kHipSpacing;	// +Y is the right
			const XMFLOAT3 hip = { 0.f, y, hipZ };
			const float shin = thighs[side] - std::max(knees[side], 0.f);	// the knee only bends backwards
			const XMFLOAT3 knee = Along(hip, LimbDirection(0.f, thighs[side]), kThighLength);
			const XMFLOAT3 ankle = Along(knee, LimbDirection(0.f, shin), kShinLength);
			PlaceLimb(renderer.FindPart(kThigh[side]), hip, 0.f, thighs[side], kThighLength);
			PlaceLimb(renderer.FindPart(kSock[side]), knee, 0.f, shin, kShinLength);

			// The boot sits forward of the ankle and tilts with the shin a little.
			if (MeshPart* boot = renderer.FindPart(kBoot[side]))
			{
				// (4 forward, 3 down) from the ankle, turned the way the limbs turn: toes up when the leg swings forward.
				const float tilt = 0.6f * shin;
				const float radians = XMConvertToRadians(tilt);
				const float c = std::cos(radians);
				const float s = std::sin(radians);
				boot->Offset = { ankle.x + 4.f * c + 3.f * s, ankle.y, ankle.z + 4.f * s - 3.f * c };
				boot->Rotation = { 0.f, -tilt, 0.f };
			}
		}

		// ---- Upper body: leans forward about the hips ----
		const float lean = XMConvertToRadians(pose.Lean);
		auto leaned = [&](float x, float y, float z)
		{
			const float up = z - kHipZ;
			return XMFLOAT3{ x + up * std::sin(lean), y, hipZ + up * std::cos(lean) };
		};

		if (MeshPart* pelvis = renderer.FindPart(prefab::kShortsPart))
		{
			pelvis->Offset = { 0.f, 0.f, hipZ + 1.f };
			pelvis->Rotation = { 0.f, 0.3f * pose.Lean, 0.f };
		}
		if (MeshPart* torso = renderer.FindPart(prefab::kShirtPart))
		{
			torso->Offset = leaned(0.f, 0.f, kTorsoZ);
			torso->Rotation = { 0.f, pose.Lean, 0.f };
		}
		if (MeshPart* neck = renderer.FindPart("Neck"))
		{
			neck->Offset = leaned(0.f, 0.f, kNeckZ);
			neck->Rotation = { 0.f, pose.Lean, 0.f };
		}
		// The head stays nearly upright while the body leans (runners look ahead).
		const XMFLOAT3 head = leaned(0.f, 0.f, kHeadZ);
		if (MeshPart* headPart = renderer.FindPart("Head"))
		{
			headPart->Offset = head;
			headPart->Rotation = { 0.f, 0.3f * pose.Lean, pose.HeadYaw };
		}
		if (MeshPart* visor = renderer.FindPart("Visor"))
		{
			// The visor turns with the head: it shows which way the player is looking (a defender
			// checking his shoulder looks away from the ball, and that is visible).
			const float yaw = XMConvertToRadians(pose.HeadYaw);
			visor->Offset = { head.x + 0.8f * kHeadRadius * std::cos(yaw), head.y + 0.8f * kHeadRadius * std::sin(yaw), head.z + 2.f };
			visor->Rotation = { 0.f, 0.f, pose.HeadYaw };
		}

		// ---- Arms: shoulder -> elbow -> wrist, hanging a little outwards ----
		const float shoulders[2] = { pose.LeftShoulder, pose.RightShoulder };
		const float elbows[2] = { pose.LeftElbow, pose.RightElbow };
		const float armsOut[2] = { pose.LeftArmOut, pose.RightArmOut };
		const float forearmsIn[2] = { pose.LeftForearmIn, pose.RightForearmIn };
		for (int side = 0; side < 2; ++side)
		{
			// Roll is about the forward axis: for the left arm (-Y) outwards is a negative roll, for the
			// right arm positive. The forearm can roll back in across the body on its own (folded arms).
			const float y = side == 0 ? -kShoulderSpacing : kShoulderSpacing;
			const float outwards = side == 0 ? -1.f : 1.f;
			const float roll = outwards * (kArmSpread + armsOut[side]);
			const float forearmRoll = roll - outwards * forearmsIn[side];
			const XMFLOAT3 shoulder = leaned(0.f, y, kShoulderZ);
			// Arm angles are relative to the body: a leaning body carries its arms back with it.
			const float upper = shoulders[side] - pose.Lean;
			const float lower = upper + std::max(elbows[side], 0.f);
			const XMFLOAT3 elbow = Along(shoulder, LimbDirection(roll, upper), kUpperArmLength);
			PlaceLimb(renderer.FindPart(kSleeve[side]), shoulder, roll, upper, kUpperArmLength);
			PlaceLimb(renderer.FindPart(kForearm[side]), elbow, forearmRoll, lower, kForearmLength);
		}
	}

	float GetStrideLength(float run)
	{
		return Lerp(140.f, 230.f, std::clamp(run, 0.f, 1.f));
	}

	Pose RunCycle(float phase, float amount, float run)
	{
		amount = std::clamp(amount, 0.f, 1.f);
		run = std::clamp(run, 0.f, 1.f);
		Pose pose;

		const float swing = amount * Lerp(22.f, 38.f, run);
		const float kneeBase = amount * Lerp(6.f, 15.f, run);
		const float kneeLift = amount * Lerp(30.f, 85.f, run);
		const float armSwing = amount * Lerp(18.f, 40.f, run);
		const float elbow = 10.f + amount * Lerp(10.f, 80.f, run);

		// The right leg leads by half a cycle on the left; each arm swings against the leg on its side.
		// The knee folds most just after the foot leaves the ground, while the leg swings forward under
		// the body, and is nearly straight when the foot lands.
		const float rightPhase = phase;
		const float leftPhase = phase + XM_PI;
		pose.RightThigh = swing * std::sin(rightPhase);
		pose.LeftThigh = swing * std::sin(leftPhase);
		pose.RightKnee = kneeBase + kneeLift * std::max(0.f, std::cos(rightPhase + 0.3f));
		pose.LeftKnee = kneeBase + kneeLift * std::max(0.f, std::cos(leftPhase + 0.3f));
		pose.RightShoulder = -armSwing * std::sin(rightPhase);
		pose.LeftShoulder = -armSwing * std::sin(leftPhase);
		pose.RightElbow = elbow;
		pose.LeftElbow = elbow;

		pose.Lean = amount * (2.f + 8.f * run);
		// Highest when the legs are furthest apart (the moment both feet are off the ground).
		pose.Bob = amount * Lerp(1.f, 4.f, run) * std::fabs(std::sin(phase));
		return pose;
	}

	void BlendShieldArms(Pose& pose, float amount)
	{
		// Arms out wide and a little back, elbows soft: the hands are where the man behind is. The body
		// leans back into him.
		amount = std::clamp(amount, 0.f, 1.f);
		pose.LeftShoulder = Lerp(pose.LeftShoulder, -12.f, amount);
		pose.RightShoulder = Lerp(pose.RightShoulder, -12.f, amount);
		pose.LeftElbow = Lerp(pose.LeftElbow, 20.f, amount);
		pose.RightElbow = Lerp(pose.RightElbow, 20.f, amount);
		pose.LeftArmOut = Lerp(pose.LeftArmOut, 62.f, amount);
		pose.RightArmOut = Lerp(pose.RightArmOut, 62.f, amount);
		pose.Lean = Lerp(pose.Lean, -4.f, amount);
	}

	void BlendFoldedArms(Pose& pose, float amount)
	{
		// Upper arms a little forward and close to the body, elbows bent so the forearms come up level in
		// front of the chest, each turned in across it to lie over the other.
		amount = std::clamp(amount, 0.f, 1.f);
		pose.LeftShoulder = Lerp(pose.LeftShoulder, 35.f, amount);
		pose.RightShoulder = Lerp(pose.RightShoulder, 39.f, amount);	// a little higher: one arm lies over the other
		pose.LeftElbow = Lerp(pose.LeftElbow, 55.f, amount);
		pose.RightElbow = Lerp(pose.RightElbow, 55.f, amount);
		pose.LeftArmOut = Lerp(pose.LeftArmOut, -4.f, amount);
		pose.RightArmOut = Lerp(pose.RightArmOut, -4.f, amount);
		pose.LeftForearmIn = Lerp(pose.LeftForearmIn, 80.f, amount);
		pose.RightForearmIn = Lerp(pose.RightForearmIn, 80.f, amount);
	}

	void BlendCrouch(Pose& pose, float amount)
	{
		// Both thighs 40 degrees forward, knees bent 80: the shins come back 40, so the feet stay under
		// the hips and on the ground with the hips 20 cm lower (43 cos 40 + 42 cos 40 = 65 cm hip to ankle).
		amount = std::clamp(amount, 0.f, 1.f);
		pose.LeftThigh = Lerp(pose.LeftThigh, 40.f, amount);
		pose.RightThigh = Lerp(pose.RightThigh, 40.f, amount);
		pose.LeftKnee = Lerp(pose.LeftKnee, 80.f, amount);
		pose.RightKnee = Lerp(pose.RightKnee, 80.f, amount);
		pose.Bob = Lerp(pose.Bob, -20.f, amount);
		pose.Lean = Lerp(pose.Lean, 28.f, amount);
		pose.LeftShoulder = Lerp(pose.LeftShoulder, 20.f, amount);
		pose.RightShoulder = Lerp(pose.RightShoulder, 20.f, amount);
		pose.LeftElbow = Lerp(pose.LeftElbow, 35.f, amount);
		pose.RightElbow = Lerp(pose.RightElbow, 35.f, amount);
		pose.LeftArmOut = Lerp(pose.LeftArmOut, 18.f, amount);
		pose.RightArmOut = Lerp(pose.RightArmOut, 18.f, amount);
	}

	void BlendLunge(Pose& pose, float amount)
	{
		// Right leg 70 degrees forward and nearly straight: the boot about 75 cm in front, 40 cm up (a poke
		// at the ball). Left thigh back 20, knee 30: that foot stays on the ground. Hips 15 cm down.
		amount = std::clamp(amount, 0.f, 1.f);
		pose.RightThigh = Lerp(pose.RightThigh, 70.f, amount);
		pose.RightKnee = Lerp(pose.RightKnee, 10.f, amount);
		pose.LeftThigh = Lerp(pose.LeftThigh, -20.f, amount);
		pose.LeftKnee = Lerp(pose.LeftKnee, 30.f, amount);
		pose.Bob = Lerp(pose.Bob, -15.f, amount);
		pose.Lean = Lerp(pose.Lean, 35.f, amount);
		pose.LeftShoulder = Lerp(pose.LeftShoulder, -30.f, amount);
		pose.RightShoulder = Lerp(pose.RightShoulder, 25.f, amount);
		pose.LeftArmOut = Lerp(pose.LeftArmOut, 30.f, amount);
		pose.RightArmOut = Lerp(pose.RightArmOut, 20.f, amount);
	}

	void AddKick(Pose& pose, float t)
	{
		if (t < 0.f || t > kKickDuration)
		{
			return;
		}

		// Wind up (leg back, knee folded), strike (leg through, knee snapping straight), follow through
		// and settle. Times in seconds; the foot passes the ball at kKickStrikeTime.
		auto smooth = [](float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); };
		float thigh = 0.f;
		float knee = 0.f;
		if (t < 0.12f)
		{
			const float s = smooth(t / 0.12f);
			thigh = Lerp(pose.RightThigh, -30.f, s);
			knee = Lerp(pose.RightKnee, 85.f, s);
		}
		else if (t < 0.26f)
		{
			const float s = smooth((t - 0.12f) / 0.14f);
			thigh = Lerp(-30.f, 50.f, s);
			knee = Lerp(85.f, 5.f, s);
		}
		else
		{
			const float s = smooth((t - 0.26f) / (kKickDuration - 0.26f));
			thigh = Lerp(50.f, pose.RightThigh, s);
			knee = Lerp(5.f, pose.RightKnee, s);
		}
		pose.RightThigh = thigh;
		pose.RightKnee = knee;

		// Balance: the opposite arm comes forward and the body leans back a little through the strike.
		const float balance = std::sin(XM_PI * std::clamp(t / kKickDuration, 0.f, 1.f));
		pose.LeftShoulder += 35.f * balance;
		pose.RightShoulder -= 20.f * balance;
		pose.Lean -= 6.f * balance;
	}
}
