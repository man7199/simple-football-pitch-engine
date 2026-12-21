#include "game/FigureSkin.h"

#include "render/ModelImport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

using namespace DirectX;

namespace ge
{
	using namespace figure;

	namespace
	{
		bool Has(const std::string& text, const char* word)
		{
			return text.find(word) != std::string::npos;
		}

		bool EndsWith(const std::string& text, const char* end)
		{
			const size_t length = std::char_traits<char>::length(end);
			return text.size() >= length && text.compare(text.size() - length, length, end) == 0;
		}

		bool StartsWith(const std::string& text, const char* start)
		{
			return text.rfind(start, 0) == 0;
		}

		/** A part as people say it (the report and the errors). */
		const char* SayPart(int part)
		{
			static const char* const kSaid[kPartCount] = {
				"pelvis", "torso", "neck", "head", "visor",
				"left upper arm", "left forearm", "left thigh", "left shin", "left foot",
				"right upper arm", "right forearm", "right thigh", "right shin", "right foot",
			};
			return part >= 0 && part < kPartCount ? kSaid[part] : "?";
		}

		/** -1 left, +1 right, 0 the name does not say. */
		int SideOf(const std::string& name)
		{
			auto says = [&](char letter, const char* word)
			{
				const std::string l(1, letter);
				return Has(name, word) || EndsWith(name, ("_" + l).c_str()) || EndsWith(name, ("." + l).c_str())
					|| EndsWith(name, (" " + l).c_str()) || Has(name, ("_" + l + "_").c_str()) || Has(name, ("." + l + "_").c_str())
					|| Has(name, (" " + l + " ").c_str()) || StartsWith(name, (l + "_").c_str()) || StartsWith(name, (l + ".").c_str());
			};
			if (says('l', "left"))
			{
				return -1;
			}
			if (says('r', "right"))
			{
				return 1;
			}
			return 0;
		}

		bool HasAny(const std::string& text, std::initializer_list<const char*> words)
		{
			for (const char* word : words)
			{
				if (Has(text, word))
				{
					return true;
				}
			}
			return false;
		}

		XMMATRIX RotationOf(const XMFLOAT3& degrees)
		{
			return XMMatrixRotationX(XMConvertToRadians(degrees.x)) * XMMatrixRotationY(XMConvertToRadians(degrees.y)) * XMMatrixRotationZ(XMConvertToRadians(degrees.z));
		}

		/** A part's frame (no scale): its own space -> the object's. */
		XMMATRIX FrameMatrix(const PartFrame& frame)
		{
			return RotationOf(frame.Rotation) * XMMatrixTranslation(frame.Offset.x, frame.Offset.y, frame.Offset.z);
		}

		/** The smallest rotation (v * M) that turns direction a into direction b. */
		XMMATRIX RotationBetween(FXMVECTOR a, FXMVECTOR b)
		{
			const float d = XMVectorGetX(XMVector3Dot(a, b));
			if (d > 0.99999f)
			{
				return XMMatrixIdentity();
			}
			XMVECTOR axis = XMVector3Cross(a, b);
			if (XMVectorGetX(XMVector3LengthSq(axis)) < 1e-10f)
			{
				// Opposite: any axis at right angles will do.
				axis = XMVector3Cross(a, XMVectorSet(1.f, 0.f, 0.f, 0.f));
				if (XMVectorGetX(XMVector3LengthSq(axis)) < 1e-6f)
				{
					axis = XMVector3Cross(a, XMVectorSet(0.f, 1.f, 0.f, 0.f));
				}
			}
			axis = XMVector3Normalize(axis);
			const float angle = std::acos(std::clamp(d, -1.f, 1.f));
			const XMMATRIX turn = XMMatrixRotationAxis(axis, angle);
			// Which way DirectXMath turns about an axis is easy to get backwards: check, and flip if needed.
			if (XMVectorGetX(XMVector3Dot(XMVector3TransformNormal(a, turn), b)) > 0.999f)
			{
				return turn;
			}
			return XMMatrixRotationAxis(axis, -angle);
		}

		XMFLOAT3 Sub(const XMFLOAT3& a, const XMFLOAT3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
		XMFLOAT3 Mid(const XMFLOAT3& a, const XMFLOAT3& b) { return { 0.5f * (a.x + b.x), 0.5f * (a.y + b.y), 0.5f * (a.z + b.z) }; }
		float Length(const XMFLOAT3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

		/** How far along a -> b the point lies, 0 at a, 1 at b. */
		float Along(const XMFLOAT3& p, const XMFLOAT3& a, const XMFLOAT3& b)
		{
			const XMFLOAT3 ab = Sub(b, a);
			const float lengthSq = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z;
			if (lengthSq < 1e-6f)
			{
				return 0.f;
			}
			const XMFLOAT3 ap = Sub(p, a);
			return (ap.x * ab.x + ap.y * ab.y + ap.z * ab.z) / lengthSq;
		}

		/** The model's joints as the figure needs them, in the figure's space. */
		struct Landmarks
		{
			XMFLOAT3 Hip[2], Knee[2], Ankle[2], Shoulder[2], Elbow[2], HandEnd[2];
			XMFLOAT3 Neck = {};
			XMFLOAT3 Head = {};
			float Top = 0.f;
		};

		/** Weights per figure part -> the four biggest, in bytes adding up to 255. */
		void PackWeights(const float (&perPart)[kPartCount], SkinnedVertex& vertex)
		{
			int order[kPartCount];
			for (int i = 0; i < kPartCount; ++i)
			{
				order[i] = i;
			}
			std::stable_sort(order, order + kPartCount, [&](int a, int b) { return perPart[a] > perPart[b]; });
			float total = 0.f;
			for (int k = 0; k < 4; ++k)
			{
				total += perPart[order[k]];
			}
			if (total <= 0.f)
			{
				vertex.Bones[0] = (uint8_t)kTorsoPart;
				vertex.Weights[0] = 255;
				return;
			}
			int sum = 0;
			for (int k = 0; k < 4; ++k)
			{
				vertex.Bones[k] = (uint8_t)order[k];
				vertex.Weights[k] = (uint8_t)std::lround(255.f * perPart[order[k]] / total);
				sum += vertex.Weights[k];
			}
			vertex.Weights[0] = (uint8_t)std::clamp(vertex.Weights[0] + (255 - sum), 0, 255);	// rounding goes to the biggest
		}
	}

	int MatchJointName(const std::string& rawName, float sideHint)
	{
		std::string name = rawName;
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		const size_t colon = name.rfind(':');	// "mixamorig:LeftArm"
		if (colon != std::string::npos)
		{
			name = name.substr(colon + 1);
		}
		if (HasAny(name, { "_ik", "ik_", "pole", "target", "ctrl", "control" }))
		{
			return -1;	// rig controls: no vertices of their own
		}
		const int side = SideOf(name) != 0 ? SideOf(name) : (sideHint < 0.f ? -1 : 1);
		auto pick = [&](int left, int right) { return side < 0 ? left : right; };

		if (HasAny(name, { "hand", "finger", "thumb", "index", "middle", "ring", "pinky", "little", "wrist", "palm", "metacarpal" }))
		{
			return pick(kForearmL, kForearmR);
		}
		if (HasAny(name, { "forearm", "lowerarm", "lower_arm", "arm_lower", "elbow" }))
		{
			return pick(kForearmL, kForearmR);
		}
		if (HasAny(name, { "upperarm", "upper_arm", "arm_upper" }))
		{
			return pick(kUpperArmL, kUpperArmR);
		}
		if (HasAny(name, { "clavicle", "shoulder", "collar", "scapula" }))
		{
			return kTorsoPart;
		}
		if (HasAny(name, { "toe", "foot", "heel", "ankle" }))
		{
			return pick(kFootL, kFootR);
		}
		if (HasAny(name, { "thigh", "upleg", "upperleg", "upper_leg", "leg_upper", "femur" }))
		{
			return pick(kThighL, kThighR);
		}
		if (HasAny(name, { "calf", "shin", "lowerleg", "lower_leg", "leg_lower", "knee", "tibia" }) || Has(name, "leg"))
		{
			return pick(kShinL, kShinR);	// a plain "leg" is the shin in Mixamo's names (LeftUpLeg, LeftLeg)
		}
		if (Has(name, "arm") && !Has(name, "armature"))
		{
			return pick(kUpperArmL, kUpperArmR);	// Mixamo: LeftArm, LeftForeArm
		}
		if (HasAny(name, { "head", "eye", "jaw", "hair", "brow", "lash", "tongue", "teeth", "tooth", "nose", "chin", "cheek", "skull", "face" }))
		{
			return kHeadPart;
		}
		if (Has(name, "neck"))
		{
			return kNeckPart;
		}
		if (HasAny(name, { "spine", "chest", "torso", "breast", "abdomen", "belly", "rib" }))
		{
			return kTorsoPart;
		}
		if (Has(name, "hip") && SideOf(name) != 0)
		{
			return pick(kThighL, kThighR);	// "LeftHip": the thigh in some rigs
		}
		if (HasAny(name, { "hip", "pelvis", "root" }))
		{
			return kPelvisPart;
		}
		return -1;
	}

	bool BuildFigureSkin(const ImportedModel& body, const ImportedModel* hair, const FigureSkinOptions& options, FigureSkin& out, std::string& error)
	{
		out = FigureSkin();
		out.HairColor = options.HairColor;
		if (body.Joints.empty())
		{
			error = "The model has no skeleton (a skin): it cannot follow the figure";
			return false;
		}

		// ---- Turn it to face +X, find its middle ----
		const XMMATRIX turn = XMMatrixRotationZ(XMConvertToRadians(options.Turn));
		auto turned = [&](const XMFLOAT3& p)
		{
			XMFLOAT3 result;
			XMStoreFloat3(&result, XMVector3TransformCoord(XMLoadFloat3(&p), turn));
			return result;
		};
		float minZ = 1e9f, maxZ = -1e9f, minY = 1e9f, maxY = -1e9f;
		for (const ImportedVertex& vertex : body.Vertices)
		{
			const XMFLOAT3 p = turned(vertex.Position);
			minZ = std::min(minZ, p.z);
			maxZ = std::max(maxZ, p.z);
			minY = std::min(minY, p.y);
			maxY = std::max(maxY, p.y);
		}
		const float middleY = 0.5f * (minY + maxY);
		if (maxZ - minZ < 1.f)
		{
			error = "The model is flat (no height)";
			return false;
		}

		// ---- Which part each joint is: by name, or as its parent ----
		const size_t jointCount = body.Joints.size();
		std::vector<int> partOf(jointCount, kPelvisPart);
		std::vector<bool> named(jointCount, false);
		for (size_t j = 0; j < jointCount; ++j)
		{
			const ImportedJoint& joint = body.Joints[j];
			const int match = MatchJointName(joint.Name, turned(joint.Position).y - middleY);
			named[j] = match >= 0;
			partOf[j] = match >= 0 ? match : (joint.Parent >= 0 ? partOf[(size_t)joint.Parent] : kPelvisPart);
			char line[160];
			std::snprintf(line, sizeof(line), "%-28s -> %s%s", joint.Name.c_str(), SayPart(partOf[j]), named[j] ? "" : " (as its parent)");
			out.Report.push_back(line);
		}

		// The first joint named for each part (joints come parents first): where that part starts.
		int start[kPartCount];
		std::fill(start, start + kPartCount, -1);
		for (size_t j = 0; j < jointCount; ++j)
		{
			if (named[j] && start[partOf[j]] < 0)
			{
				start[partOf[j]] = (int)j;
			}
		}
		const int required[] = { kThighL, kShinL, kFootL, kUpperArmL, kForearmL, kThighR, kShinR, kFootR, kUpperArmR, kForearmR, kHeadPart };
		std::string missing;
		for (int part : required)
		{
			if (start[part] < 0)
			{
				missing += missing.empty() ? "" : ", ";
				missing += SayPart(part);
			}
		}
		if (!missing.empty())
		{
			error = "No joints found for: " + missing + " (see the joint list)";
			return false;
		}

		// ---- Size and place: feet on the ground, hips over the origin ----
		const float scale = options.Height > 0.f ? options.Height / (maxZ - minZ) : 1.f;
		const XMFLOAT3 hipL = turned(body.Joints[(size_t)start[kThighL]].Position);
		const XMFLOAT3 hipR = turned(body.Joints[(size_t)start[kThighR]].Position);
		const XMFLOAT3 pivot = { 0.5f * (hipL.x + hipR.x), 0.5f * (hipL.y + hipR.y), minZ };
		auto place = [&](const XMFLOAT3& p)
		{
			const XMFLOAT3 t = turned(p);
			return XMFLOAT3{ (t.x - pivot.x) * scale, (t.y - pivot.y) * scale, (t.z - pivot.z) * scale };
		};
		auto jointAt = [&](int part) { return place(body.Joints[(size_t)start[part]].Position); };

		Landmarks marks;
		const int thigh[2] = { kThighL, kThighR }, shin[2] = { kShinL, kShinR }, foot[2] = { kFootL, kFootR };
		const int upper[2] = { kUpperArmL, kUpperArmR }, forearm[2] = { kForearmL, kForearmR };
		for (int side = 0; side < 2; ++side)
		{
			marks.Hip[side] = jointAt(thigh[side]);
			marks.Knee[side] = jointAt(shin[side]);
			marks.Ankle[side] = jointAt(foot[side]);
			marks.Shoulder[side] = jointAt(upper[side]);
			marks.Elbow[side] = jointAt(forearm[side]);
			// The hand's end: the forearm's joint furthest from the elbow (a fingertip, or the wrist).
			marks.HandEnd[side] = marks.Elbow[side];
			for (size_t j = 0; j < jointCount; ++j)
			{
				const XMFLOAT3 p = place(body.Joints[j].Position);
				if (partOf[j] == forearm[side] && Length(Sub(p, marks.Elbow[side])) > Length(Sub(marks.HandEnd[side], marks.Elbow[side])))
				{
					marks.HandEnd[side] = p;
				}
			}
		}
		marks.Head = jointAt(kHeadPart);
		marks.Neck = start[kNeckPart] >= 0 ? jointAt(kNeckPart) : XMFLOAT3{ marks.Head.x, marks.Head.y, marks.Head.z - 8.f };
		marks.Top = (maxZ - minZ) * scale;

		// ---- The figure takes the model's measurements ----
		Proportions& p = out.Body;
		auto average = [](float a, float b) { return 0.5f * (a + b); };
		p.HipZ = average(marks.Hip[0].z, marks.Hip[1].z);
		p.HipSpacing = average(std::fabs(marks.Hip[0].y), std::fabs(marks.Hip[1].y));
		p.ThighLength = average(Length(Sub(marks.Knee[0], marks.Hip[0])), Length(Sub(marks.Knee[1], marks.Hip[1])));
		p.ShinLength = average(Length(Sub(marks.Ankle[0], marks.Knee[0])), Length(Sub(marks.Ankle[1], marks.Knee[1])));
		p.ShoulderZ = average(marks.Shoulder[0].z, marks.Shoulder[1].z);
		p.ShoulderX = average(marks.Shoulder[0].x, marks.Shoulder[1].x);
		p.ShoulderSpacing = average(std::fabs(marks.Shoulder[0].y), std::fabs(marks.Shoulder[1].y));
		p.UpperArmLength = average(Length(Sub(marks.Elbow[0], marks.Shoulder[0])), Length(Sub(marks.Elbow[1], marks.Shoulder[1])));
		p.ForearmLength = average(Length(Sub(marks.HandEnd[0], marks.Elbow[0])), Length(Sub(marks.HandEnd[1], marks.Elbow[1])));
		p.TorsoZ = p.HipZ + 0.6f * (p.ShoulderZ - p.HipZ);
		p.NeckZ = marks.Neck.z;
		p.HeadZ = average(marks.Head.z, marks.Top);
		p.HeadRadius = std::max(0.5f * (marks.Top - marks.Head.z), 5.f);
		char line[200];
		std::snprintf(line, sizeof(line), "Measurements: %.0f cm tall, hips %.0f cm, thigh %.0f, shin %.0f, shoulders %.0f cm, upper arm %.0f, forearm and hand %.0f",
			marks.Top, p.HipZ, p.ThighLength, p.ShinLength, p.ShoulderZ, p.UpperArmLength, p.ForearmLength);
		out.Report.insert(out.Report.begin(), line);

		// ---- Bind: each part's frame with the model standing as it is in the file ----
		PartFrame rest[kPartCount];
		ComputeFrames(Pose(), p, rest);
		const XMVECTOR down = XMVectorSet(0.f, 0.f, -1.f, 0.f);	// a limb part's length runs along its -Z
		auto limbBind = [&](int part, const XMFLOAT3& from, const XMFLOAT3& to)
		{
			const XMMATRIX restRotation = RotationOf(rest[part].Rotation);
			const XMVECTOR restDirection = XMVector3TransformNormal(down, restRotation);
			const XMVECTOR modelDirection = XMVector3Normalize(XMLoadFloat3(&to) - XMLoadFloat3(&from));
			const XMFLOAT3 centre = Mid(from, to);
			return restRotation * RotationBetween(restDirection, modelDirection) * XMMatrixTranslation(centre.x, centre.y, centre.z);
		};
		XMMATRIX bind[kPartCount];
		for (int i = 0; i < kPartCount; ++i)
		{
			bind[i] = FrameMatrix(rest[i]);	// the body, neck and head: as the figure stands
		}
		for (int side = 0; side < 2; ++side)
		{
			bind[thigh[side]] = limbBind(thigh[side], marks.Hip[side], marks.Knee[side]);
			bind[shin[side]] = limbBind(shin[side], marks.Knee[side], marks.Ankle[side]);
			bind[upper[side]] = limbBind(upper[side], marks.Shoulder[side], marks.Elbow[side]);
			bind[forearm[side]] = limbBind(forearm[side], marks.Elbow[side], marks.HandEnd[side]);
			// The boot: as the figure's, moved to the model's ankle.
			const XMFLOAT3 shinCentre = rest[shin[side]].Offset;
			XMFLOAT3 shinDirection;
			XMStoreFloat3(&shinDirection, XMVector3TransformNormal(down, RotationOf(rest[shin[side]].Rotation)));
			const XMFLOAT3 restAnkle = { shinCentre.x + shinDirection.x * 0.5f * p.ShinLength, shinCentre.y + shinDirection.y * 0.5f * p.ShinLength,
				shinCentre.z + shinDirection.z * 0.5f * p.ShinLength };
			const XMFLOAT3 offset = Sub(marks.Ankle[side], restAnkle);
			bind[foot[side]] = bind[foot[side]] * XMMatrixTranslation(offset.x, offset.y, offset.z);
		}
		for (int i = 0; i < kPartCount; ++i)
		{
			XMStoreFloat4x4(&out.InverseBind[i], XMMatrixInverse(nullptr, bind[i]));
		}

		// ---- The vertices: weights per part, colour slot per body region ----
		auto regionOf = [&](const ImportedModel& model, const ImportedVertex& vertex, int part, const XMFLOAT3& at, bool isHair)
		{
			std::string material = vertex.Material < model.Materials.size() ? model.Materials[vertex.Material] : "";
			std::transform(material.begin(), material.end(), material.begin(), [](unsigned char c) { return (char)std::tolower(c); });
			if (isHair || HasAny(material, { "hair", "brow", "lash", "beard" }))
			{
				return kRegionHair;
			}
			if (Has(material, "eye"))
			{
				return kRegionEyes;
			}
			const int side = (part == kUpperArmR || part == kThighR || part == kShinR || part == kForearmR || part == kFootR) ? 1 : 0;
			switch (part)
			{
			case kTorsoPart:
				return kRegionShirt;
			case kPelvisPart:
				return kRegionShorts;
			case kUpperArmL:
			case kUpperArmR:
				return Along(at, marks.Shoulder[side], marks.Elbow[side]) < 0.55f ? kRegionSleeve : kRegionSkin;	// short sleeves
			case kThighL:
			case kThighR:
				return Along(at, marks.Hip[side], marks.Knee[side]) < 0.45f ? kRegionShorts : kRegionSkin;
			case kShinL:
			case kShinR:
				return Along(at, marks.Knee[side], marks.Ankle[side]) > 0.3f ? kRegionSocks : kRegionSkin;
			case kFootL:
			case kFootR:
				return kRegionBoots;
			default:
				return kRegionSkin;
			}
		};
		auto addModel = [&](const ImportedModel& model, bool isHair)
		{
			// Hair is its own file: its joints (if any) matched the same way, or it hangs on the head.
			std::vector<int> parts(model.Joints.size(), kHeadPart);
			if (!isHair)
			{
				parts = partOf;
			}
			else
			{
				for (size_t j = 0; j < model.Joints.size(); ++j)
				{
					const int match = MatchJointName(model.Joints[j].Name, turned(model.Joints[j].Position).y - middleY);
					parts[j] = match >= 0 ? match : (model.Joints[j].Parent >= 0 ? parts[(size_t)model.Joints[j].Parent] : kHeadPart);
				}
			}
			const uint32_t base = (uint32_t)out.Mesh.Vertices.size();
			for (const ImportedVertex& source : model.Vertices)
			{
				float perPart[kPartCount] = {};
				for (int k = 0; k < 4; ++k)
				{
					if (source.Weights[k] > 0.f && source.Joints[k] < parts.size())
					{
						perPart[parts[source.Joints[k]]] += source.Weights[k];
					}
				}
				if (isHair && *std::max_element(perPart, perPart + kPartCount) <= 0.f)
				{
					perPart[kHeadPart] = 1.f;
				}
				SkinnedVertex vertex;
				vertex.Position = place(source.Position);
				XMStoreFloat3(&vertex.Normal, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&source.Normal), turn)));
				PackWeights(perPart, vertex);
				vertex.Region = regionOf(model, source, vertex.Bones[0], vertex.Position, isHair);
				out.Mesh.Vertices.push_back(vertex);
			}
			for (uint32_t index : model.Indices)
			{
				out.Mesh.Indices.push_back(base + index);
			}
		};
		addModel(body, false);
		if (hair != nullptr)
		{
			addModel(*hair, true);
		}
		std::snprintf(line, sizeof(line), "%zu vertices, %zu triangles%s", out.Mesh.Vertices.size(), out.Mesh.Indices.size() / 3, hair != nullptr ? " (with the hair)" : "");
		out.Report.insert(out.Report.begin() + 1, line);
		return true;
	}

	void CollapseSkinBone(const FigureSkin& skin, const PartFrame& frame, int part, XMFLOAT4X4& bone)
	{
		XMStoreFloat4x4(&bone, XMLoadFloat4x4(&skin.InverseBind[part]) * XMMatrixScaling(0.f, 0.f, 0.f) * FrameMatrix(frame));
	}

	void ComputeSkinMatrices(const FigureSkin& skin, const PartFrame frames[kPartCount], XMFLOAT4X4* bones)
	{
		for (int i = 0; i < kPartCount; ++i)
		{
			XMStoreFloat4x4(&bones[i], XMLoadFloat4x4(&skin.InverseBind[i]) * FrameMatrix(frames[i]));
		}
		XMStoreFloat4x4(&bones[kPartCount], XMMatrixIdentity());	// SkinnedPart has one spare
	}
}
