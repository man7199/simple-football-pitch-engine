#include "game/Prefabs.h"

#include "game/AiManager.h"
#include "game/BallComponent.h"
#include "game/DeadZoneComponent.h"
#include "game/Figure.h"
#include "game/GameManager.h"
#include "render/MeshLibrary.h"
#include "render/MeshRenderer.h"
#include "scene/Scene.h"

#include "gpu/ShaderTypes.h"

#include <string>

using namespace DirectX;

namespace ge::prefab
{
	namespace
	{
		// The old capsule bot's meshes, still registered so scenes saved before the figure load (the
		// editor then rebuilds those bots as figures). The figure itself is in game/Figure.cpp.
		constexpr float kLegRadius = 8.f;
		constexpr float kLegLength = 92.f;
		constexpr float kTorsoRadius = 21.f;
		constexpr float kTorsoLength = 80.f;
		constexpr float kArmRadius = 6.f;
		constexpr float kArmLength = 70.f;

		// ---- The stand, in cm ----
		// Built facing +X (the pitch is in front, at +X), the front edge on x = 0, length along Y, rows
		// climbing backwards towards -X. A row is 80 cm deep and 40 cm higher than the one in front
		// (a 27 degree rake, typical for a modern stand).
		constexpr int kStandRows = 25;
		constexpr float kRowDepth = 80.f;
		constexpr float kRowRise = 40.f;
		constexpr float kFirstRowHeight = 150.f;	// the front row stands above the pitch, so people see over the barrier
		constexpr int kSeatsPerBlock = 20;			// seats between two aisles
		constexpr float kSeatPitch = 50.f;			// centre to centre
		constexpr float kAisleWidth = 120.f;
		constexpr int kStandBlocks = 9;
		// Exactly 9 blocks and 9 aisles long (100.8 m, about the pitch): each end has half an aisle, so
		// two stands put end to end (ENDLESS) join on an ordinary aisle and repeat without a seam.
		constexpr float kStandLength = (float)kStandBlocks * (kSeatsPerBlock * kSeatPitch + kAisleWidth);
		constexpr float kBarrierHeight = 110.f;
		const XMFLOAT3 kConcreteColor = { 0.30f, 0.29f, 0.27f };		// above the first row's floor
		constexpr float kWallThickness = 30.f;

		float RowFloorHeight(int row)
		{
			return kFirstRowHeight + (float)row * kRowRise;
		}

		/** Seat blocks and aisles along the stand: calls visit(blockStartY) for each block, centred on y = 0. */
		struct StandLayout
		{
			int Blocks;
			float FirstBlockY;
			float BlockStride;

			StandLayout()
			{
				Blocks = kStandBlocks;
				BlockStride = kSeatsPerBlock * kSeatPitch + kAisleWidth;
				FirstBlockY = -0.5f * kStandLength + 0.5f * kAisleWidth;
			}

			float GetAisleCentre(int aisleIndex) const	// aisleIndex 0 .. Blocks - 2, between block i and i + 1
			{
				return FirstBlockY + (float)aisleIndex * BlockStride + kSeatsPerBlock * kSeatPitch + 0.5f * kAisleWidth;
			}
		};

		float BackHeight() { return RowFloorHeight(kStandRows - 1) + 300.f; }
		float BackWallX() { return -(float)kStandRows * kRowDepth - 0.5f * kWallThickness; }
		float FrontHeight() { return kFirstRowHeight + kBarrierHeight; }

		/**
		 * Terraces (one solid step per row), front barrier and back wall, exactly kStandLength long: the
		 * part that repeats. Nothing sticks out past the ends, so stands put end to end only touch
		 * (overlapping faces would flicker).
		 */
		MeshData BuildStandConcrete()
		{
			MeshData data;
			const float halfLength = 0.5f * kStandLength;
			for (int row = 0; row < kStandRows; ++row)
			{
				const float height = RowFloorHeight(row);
				const float centreX = -((float)row + 0.5f) * kRowDepth;
				data.AppendBox({ centreX, 0.f, 0.5f * height }, { 0.5f * kRowDepth, halfLength, 0.5f * height });
			}
			data.AppendBox({ 0.5f * kWallThickness, 0.f, 0.5f * FrontHeight() }, { 0.5f * kWallThickness, halfLength, 0.5f * FrontHeight() });
			data.AppendBox({ BackWallX(), 0.f, 0.5f * BackHeight() }, { 0.5f * kWallThickness, halfLength, 0.5f * BackHeight() });
			return data;
		}

		/**
		 * The ends of a single stand: the side walls, stepping up with the rows, and the corners of the
		 * front barrier and back wall that meet them. A separate part, so ENDLESS can leave it off.
		 */
		MeshData BuildStandEnds()
		{
			MeshData data;
			const float halfLength = 0.5f * kStandLength;
			for (float side : { -1.f, 1.f })
			{
				const float wallY = side * (halfLength + 0.5f * kWallThickness);
				for (int row = 0; row < kStandRows; ++row)
				{
					// A little higher than each row.
					const float wallHeight = RowFloorHeight(row) + kBarrierHeight;
					data.AppendBox({ -((float)row + 0.5f) * kRowDepth, wallY, 0.5f * wallHeight }, { 0.5f * kRowDepth, 0.5f * kWallThickness, 0.5f * wallHeight });
				}
				data.AppendBox({ 0.5f * kWallThickness, wallY, 0.5f * FrontHeight() }, { 0.5f * kWallThickness, 0.5f * kWallThickness, 0.5f * FrontHeight() });
				data.AppendBox({ BackWallX(), wallY, 0.5f * BackHeight() }, { 0.5f * kWallThickness, 0.5f * kWallThickness, 0.5f * BackHeight() });
			}
			return data;
		}

		/** A half-height step in each aisle on every row, so the aisles are stairs. */
		MeshData BuildStandSteps()
		{
			MeshData data;
			const StandLayout layout;
			for (int row = 0; row + 1 < kStandRows; ++row)
			{
				const float top = RowFloorHeight(row) + 0.5f * kRowRise;
				const float centreX = -((float)row + 0.75f) * kRowDepth;	// the back half of the row
				for (int aisle = 0; aisle + 1 < layout.Blocks; ++aisle)
				{
					data.AppendBox({ centreX, layout.GetAisleCentre(aisle), 0.5f * top }, { 0.25f * kRowDepth, 0.5f * kAisleWidth - 10.f, 0.5f * top });
				}
				// The half aisles at the ends get half a step each: two stands end to end make a whole one.
				const float halfStep = 0.25f * kAisleWidth - 5.f;
				for (float side : { -1.f, 1.f })
				{
					data.AppendBox({ centreX, side * (0.5f * kStandLength - halfStep), 0.5f * top }, { 0.25f * kRowDepth, halfStep, 0.5f * top });
				}
			}
			return data;
		}

		/** Every seat of the stand in one mesh: a pan, a back rest and a post each, facing +X. */
		MeshData BuildStandSeats()
		{
			MeshData data;
			const StandLayout layout;
			const MeshData pan = MeshBuilder::Box({ 19.f, 22.f, 3.f });
			const MeshData back = MeshBuilder::Box({ 3.f, 22.f, 20.f });
			const MeshData post = MeshBuilder::Box({ 5.f, 6.f, 20.f });

			for (int row = 0; row < kStandRows; ++row)
			{
				const float floor = RowFloorHeight(row);
				const float rowFront = -(float)row * kRowDepth;
				for (int block = 0; block < layout.Blocks; ++block)
				{
					for (int seat = 0; seat < kSeatsPerBlock; ++seat)
					{
						const float y = layout.FirstBlockY + (float)block * layout.BlockStride + ((float)seat + 0.5f) * kSeatPitch;
						data.Append(pan, { rowFront - 30.f, y, floor + 42.f });
						data.Append(back, { rowFront - 52.f, y, floor + 62.f });
						data.Append(post, { rowFront - 40.f, y, floor + 20.f });
					}
				}
			}
			return data;
		}

		MeshPart MakePart(const char* name, const Mesh* mesh, const XMFLOAT3& offset, const XMFLOAT3& scale, const XMFLOAT3& color, float gloss)
		{
			MeshPart part;
			part.Name = name;
			part.Geometry = mesh;
			part.Offset = offset;
			part.Scale = scale;
			part.Color = color;
			part.Material = OBJECT_MATERIAL_PLAIN;
			part.Gloss = gloss;
			return part;
		}
	}

	void RegisterMeshes(GpuDevice& device, MeshLibrary& meshes)
	{
		meshes.Add(device, "BotLeg", MeshBuilder::Capsule(kLegRadius, kLegLength, 16, 6));
		meshes.Add(device, "BotTorso", MeshBuilder::Capsule(kTorsoRadius, kTorsoLength, 24, 8));
		meshes.Add(device, "BotArm", MeshBuilder::Capsule(kArmRadius, kArmLength, 12, 4));	// the old bots (scenes saved before the figure)
		figure::RegisterMeshes(device, meshes);

		// One mesh per material, shared by both stands: about 330k vertices of seats in a single draw.
		meshes.Add(device, "StandConcrete", BuildStandConcrete());
		meshes.Add(device, "StandEnds", BuildStandEnds());
		meshes.Add(device, "StandSteps", BuildStandSteps());
		meshes.Add(device, "StandSeats", BuildStandSeats());
	}

	float GetStandLength()
	{
		return kStandLength;
	}

	void AddStandEnds(MeshRenderer& renderer, const MeshLibrary& meshes)
	{
		if (renderer.FindPart(kStandEndsPart) == nullptr)
		{
			renderer.Parts.push_back(MakePart(kStandEndsPart, meshes.Get("StandEnds"), { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f }, kConcreteColor, 0.05f));
		}
	}

	GameObject& CreateStand(Scene& scene, const MeshLibrary& meshes, const XMFLOAT2& groundPosition, float yawDegrees, const XMFLOAT3& seatColor)
	{
		GameObject& object = scene.CreateObject("Stand");
		MeshRenderer& renderer = object.AddComponent<MeshRenderer>();
		const XMFLOAT3 zero = { 0.f, 0.f, 0.f };
		const XMFLOAT3 one = { 1.f, 1.f, 1.f };
		renderer.Parts.push_back(MakePart("Concrete", meshes.Get("StandConcrete"), zero, one, kConcreteColor, 0.05f));
		renderer.Parts.push_back(MakePart(kStandEndsPart, meshes.Get("StandEnds"), zero, one, kConcreteColor, 0.05f));
		renderer.Parts.push_back(MakePart("Aisle steps", meshes.Get("StandSteps"), zero, one, { 0.45f, 0.44f, 0.40f }, 0.05f));
		renderer.Parts.push_back(MakePart(kSeatsPart, meshes.Get("StandSeats"), zero, one, seatColor, 0.4f));
		renderer.Shadow = ShadowCaster::Scenery;	// its shadow can be switched off on its own (Grass and rendering > Shadows)

		Transform& transform = object.GetTransform();
		transform.Position = { groundPosition.x, groundPosition.y, 0.f };
		transform.Yaw = yawDegrees;
		return object;
	}

	GameObject& CreateGameManager(Scene& scene)
	{
		GameObject::Id ball = GameObject::kInvalidId;
		GameObject::Id home = GameObject::kInvalidId;
		GameObject::Id away = GameObject::kInvalidId;
		GameObject::Id anyBot = GameObject::kInvalidId;
		GameObject::Id secondBot = GameObject::kInvalidId;
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			if (ball == GameObject::kInvalidId && object->GetComponent<BallComponent>() != nullptr)
			{
				ball = object->GetId();
			}
			if (const BotComponent* bot = object->GetComponent<BotComponent>())
			{
				if (anyBot == GameObject::kInvalidId)
				{
					anyBot = object->GetId();
				}
				else if (secondBot == GameObject::kInvalidId)
				{
					secondBot = object->GetId();
				}
				if (bot->Role == BotRole::Outfield)
				{
					GameObject::Id& slot = bot->Side == TeamSide::Home ? home : away;
					if (slot == GameObject::kInvalidId)
					{
						slot = object->GetId();
					}
				}
			}
		}

		GameObject& object = scene.CreateObject("Game Manager");
		GameManagerComponent& manager = object.AddComponent<GameManagerComponent>();
		manager.Ball = ball;
		if (const DeadZoneComponent* zone = scene.FindComponent<DeadZoneComponent>())
		{
			manager.DeadZone = zone->GetOwner()->GetId();
		}
		manager.FriendlyBotTemplate = away != GameObject::kInvalidId ? away : anyBot;
		manager.EnemyBotTemplate = home != GameObject::kInvalidId ? home : (secondBot != GameObject::kInvalidId ? secondBot : anyBot);
		return object;
	}

	GameObject& CreateAiManager(Scene& scene)
	{
		GameObject& object = scene.CreateObject("AI Manager");
		object.AddComponent<AiManagerComponent>();
		return object;
	}

	void CreateStadiumStands(Scene& scene, const MeshLibrary& meshes, float pitchWidth)
	{
		// 7 m between the touchline and the front of each stand (room for the benches and the cameras).
		const float frontY = 0.5f * pitchWidth + 700.f;
		CreateStand(scene, meshes, { 0.f, -frontY }, 90.f, { 0.42f, 0.03f, 0.03f });	// faces +Y; home red
		CreateStand(scene, meshes, { 0.f, frontY }, -90.f, { 0.03f, 0.08f, 0.40f });	// faces -Y; away blue
	}

	GameObject& CreateFootball(Scene& scene, const MeshLibrary& meshes, const XMFLOAT2& groundPosition)
	{
		GameObject& object = scene.CreateObject("Football");
		BallComponent& ball = object.AddComponent<BallComponent>();

		MeshRenderer& renderer = object.AddComponent<MeshRenderer>();
		MeshPart part = MakePart(kBallPart, meshes.Get(MeshLibrary::kSphere), { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f }, { 1.f, 1.f, 1.f }, 0.55f);
		part.Material = OBJECT_MATERIAL_FOOTBALL;
		renderer.Parts.push_back(part);

		// Resting on the ground: the centre is one radius up.
		object.GetTransform().Position = { groundPosition.x, groundPosition.y, ball.Radius };
		object.ValidateComponents();	// sizes the mesh to the radius
		return object;
	}

	GameObject& CreateBot(Scene& scene, const MeshLibrary& meshes, const XMFLOAT2& groundPosition, float yawDegrees, TeamSide side, BotRole role)
	{
		GameObject& object = scene.CreateObject(std::string(side == TeamSide::Home ? "Home" : "Away") + (role == BotRole::Goalkeeper ? " Keeper" : " Bot"));
		BotComponent& bot = object.AddComponent<BotComponent>();
		bot.Side = side;
		bot.Role = role;
		bot.ShirtNumber = role == BotRole::Goalkeeper ? 1 : 7;

		// A figure with hips, knees, shoulders and elbows; the Bot poses it in play mode.
		MeshRenderer& renderer = object.AddComponent<MeshRenderer>();
		figure::Build(renderer, meshes);

		Transform& transform = object.GetTransform();
		transform.Position = { groundPosition.x, groundPosition.y, 0.f };
		transform.Yaw = yawDegrees;

		object.ValidateComponents();	// paints the kit
		return object;
	}

	GameObject& CreateDeadZone(Scene& scene, const MeshLibrary& meshes, const XMFLOAT2& groundPosition)
	{
		GameObject& object = scene.CreateObject("Dead Zone");
		object.AddComponent<DeadZoneComponent>();
		MeshRenderer& renderer = object.AddComponent<MeshRenderer>();
		renderer.Parts.push_back(MakePart(kDeadZoneWallPart, meshes.Get(MeshLibrary::kBox), { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f }, { 0.55f, 0.015f, 0.01f }, 0.3f));
		object.GetTransform().Position = { groundPosition.x, groundPosition.y, 0.f };
		object.ValidateComponents();	// sizes the wall

		// The Game Manager uses the first one there is.
		if (GameManagerComponent* manager = scene.FindComponent<GameManagerComponent>())
		{
			if (scene.Find(manager->DeadZone) == nullptr)
			{
				manager->DeadZone = object.GetId();
			}
		}
		return object;
	}
}
