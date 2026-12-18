#include "game/Figure.h"

#include <DirectXMath.h>
#include <algorithm>
#include <cmath>

using namespace DirectX;

// The figure's poses and its forward kinematics: no rendering here (Figure.cpp puts the result on a
// MeshRenderer), so the tests can pose it too.
namespace ge::figure
{
	namespace
	{
		constexpr float kArmSpread = 8.f;			// degrees the arms hang out from the body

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
		void PlaceLimb(PartFrame& frame, const XMFLOAT3& joint, float roll, float swing, float length)
		{
			frame.Offset = Along(joint, LimbDirection(roll, swing), 0.5f * length);
			frame.Rotation = { roll, -swing, 0.f };
		}
	}

	const char* GetPartName(int index)
	{
		static const char* const kNames[kPartCount] = {
			"Shorts", "Shirt", "Neck", "Head", "Visor",
			"SleeveL", "ForearmL", "ThighL", "SockL", "BootL",
			"SleeveR", "ForearmR", "ThighR", "SockR", "BootR",
		};
		return index >= 0 && index < kPartCount ? kNames[index] : "";
	}

	void ComputeFrames(const Pose& pose, const Proportions& body, PartFrame frames[kPartCount])
	{
		const float hipZ = body.HipZ + pose.Bob;

		// ---- Legs: hip -> knee -> ankle ----
		const float thighs[2] = { pose.LeftThigh, pose.RightThigh };
		const float knees[2] = { pose.LeftKnee, pose.RightKnee };
		const int thighPart[2] = { kThighL, kThighR };
		const int shinPart[2] = { kShinL, kShinR };
		const int footPart[2] = { kFootL, kFootR };
		for (int side = 0; side < 2; ++side)
		{
			const float y = side == 0 ? -body.HipSpacing : body.HipSpacing;	// +Y is the right
			const XMFLOAT3 hip = { 0.f, y, hipZ };
			const float shin = thighs[side] - std::max(knees[side], 0.f);	// the knee only bends backwards
			const XMFLOAT3 knee = Along(hip, LimbDirection(0.f, thighs[side]), body.ThighLength);
			const XMFLOAT3 ankle = Along(knee, LimbDirection(0.f, shin), body.ShinLength);
			PlaceLimb(frames[thighPart[side]], hip, 0.f, thighs[side], body.ThighLength);
			PlaceLimb(frames[shinPart[side]], knee, 0.f, shin, body.ShinLength);

			// The boot sits forward of the ankle and tilts with the shin a little.
			// (4 forward, 3 down) from the ankle, turned the way the limbs turn: toes up when the leg swings forward.
			const float tilt = 0.6f * shin;
			const float radians = XMConvertToRadians(tilt);
			const float c = std::cos(radians);
			const float s = std::sin(radians);
			frames[footPart[side]].Offset = { ankle.x + 4.f * c + 3.f * s, ankle.y, ankle.z + 4.f * s - 3.f * c };
			frames[footPart[side]].Rotation = { 0.f, -tilt, 0.f };
		}

		// ---- Upper body: leans forward about the hips ----
		const float lean = XMConvertToRadians(pose.Lean);
		auto leaned = [&](float x, float y, float z)
		{
			const float up = z - body.HipZ;
			return XMFLOAT3{ x + up * std::sin(lean), y, hipZ + up * std::cos(lean) };
		};

		frames[kPelvisPart].Offset = { 0.f, 0.f, hipZ + 1.f };
		frames[kPelvisPart].Rotation = { 0.f, 0.3f * pose.Lean, 0.f };
		frames[kTorsoPart].Offset = leaned(0.f, 0.f, body.TorsoZ);
		frames[kTorsoPart].Rotation = { 0.f, pose.Lean, 0.f };
		frames[kNeckPart].Offset = leaned(0.f, 0.f, body.NeckZ);
		frames[kNeckPart].Rotation = { 0.f, pose.Lean, 0.f };
		// The head stays nearly upright while the body leans (runners look ahead).
		const XMFLOAT3 head = leaned(0.f, 0.f, body.HeadZ);
		frames[kHeadPart].Offset = head;
		frames[kHeadPart].Rotation = { 0.f, 0.3f * pose.Lean, pose.HeadYaw };
		// The visor turns with the head: it shows which way the player is looking (a defender
		// checking his shoulder looks away from the ball, and that is visible).
		const float yaw = XMConvertToRadians(pose.HeadYaw);
		frames[kVisorPart].Offset = { head.x + 0.8f * body.HeadRadius * std::cos(yaw), head.y + 0.8f * body.HeadRadius * std::sin(yaw), head.z + 2.f };
		frames[kVisorPart].Rotation = { 0.f, 0.f, pose.HeadYaw };

		// ---- Arms: shoulder -> elbow -> wrist, hanging a little outwards ----
		const float shoulders[2] = { pose.LeftShoulder, pose.RightShoulder };
		const float elbows[2] = { pose.LeftElbow, pose.RightElbow };
		const float armsOut[2] = { pose.LeftArmOut, pose.RightArmOut };
		const float forearmsIn[2] = { pose.LeftForearmIn, pose.RightForearmIn };
		const int upperPart[2] = { kUpperArmL, kUpperArmR };
		const int forearmPart[2] = { kForearmL, kForearmR };
		for (int side = 0; side < 2; ++side)
		{
			// Roll is about the forward axis: for the left arm (-Y) outwards is a negative roll, for the
			// right arm positive. The forearm can roll back in across the body on its own (folded arms).
			const float y = side == 0 ? -body.ShoulderSpacing : body.ShoulderSpacing;
			const float outwards = side == 0 ? -1.f : 1.f;
			const float roll = outwards * (kArmSpread + armsOut[side]);
			const float forearmRoll = roll - outwards * forearmsIn[side];
			const XMFLOAT3 shoulder = leaned(body.ShoulderX, y, body.ShoulderZ);
			// Arm angles are relative to the body: a leaning body carries its arms back with it.
			const float upper = shoulders[side] - pose.Lean;
			const float lower = upper + std::max(elbows[side], 0.f);
			const XMFLOAT3 elbow = Along(shoulder, LimbDirection(roll, upper), body.UpperArmLength);
			PlaceLimb(frames[upperPart[side]], shoulder, roll, upper, body.UpperArmLength);
			PlaceLimb(frames[forearmPart[side]], elbow, forearmRoll, lower, body.ForearmLength);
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

	void BlendHandsUp(Pose& pose, float amount)
	{
		// The upper arms swung forward and on up past the head (a shoulder angle of 180 points straight
		// up), elbows nearly straight, the hands a little apart; one a touch higher than the other.
		amount = std::clamp(amount, 0.f, 1.f);
		pose.LeftShoulder = Lerp(pose.LeftShoulder, 165.f, amount);
		pose.RightShoulder = Lerp(pose.RightShoulder, 158.f, amount);
		pose.LeftElbow = Lerp(pose.LeftElbow, 12.f, amount);
		pose.RightElbow = Lerp(pose.RightElbow, 12.f, amount);
		pose.LeftArmOut = Lerp(pose.LeftArmOut, 16.f, amount);
		pose.RightArmOut = Lerp(pose.RightArmOut, 16.f, amount);
		pose.LeftForearmIn = Lerp(pose.LeftForearmIn, 0.f, amount);
		pose.RightForearmIn = Lerp(pose.RightForearmIn, 0.f, amount);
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
