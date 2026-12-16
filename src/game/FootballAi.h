#pragma once

#include "ai/Agent.h"
#include "ai/Perception.h"
#include "ai/SpatialGrid.h"

#include <DirectXMath.h>
#include <cstdint>
#include <vector>

namespace ge
{
	class BallComponent;

	/**
	 * ScanPass' AI, built on the engine's behaviour trees (ai/). Two kinds of bot:
	 *
	 * Opponents (red) defend. Each marks one team-mate and, by priority:
	 *   1. cuts out a pass it can reach first (it must have SEEN the ball moving: reaction time, and its
	 *      head pointing the right way);
	 *   2. closes down the man it marks once he has passed back;
	 *   3. holds the passing lane between the passer and its man, from where it BELIEVES its man is;
	 *      the more the passer looks at that man, the further into the lane it steps (it reads his eyes);
	 *   4. otherwise holds its place.
	 *   Alongside, its head: it glances over its shoulder at its man every few seconds (it cannot see him
	 *   while watching the ball, so its belief goes stale), and otherwise watches the ball. While it
	 *   glances away, a pass can get past it: it has not seen it.
	 *
	 * Team-mates (blue) help. By priority: wait to pass back if holding the ball; meet a pass that is
	 * theirs; otherwise move into space: every so often score a ring of spots around their place by how
	 * open the passing lane from the player is (spatial grid), how far the nearest opponent is, and how
	 * far it strays from their place, and go to the best one.
	 *
	 * Difficulty (AiProfile, one per level) is how sharp the opponents' senses and reads are, not how
	 * fast they run: reaction time, field of view, how often they check their shoulder, how much they read
	 * the passer's eyes, how far they will leave their man to cut a pass out.
	 *
	 * Types (FriendType, EnemyType): on top of that, each bot gets a character for the run, which decides
	 * where it stands and how it moves. Type 0 is the plain behaviour above. The types are only positions,
	 * movement, reactions and poses; who gets the ball is still the Game Manager's call.
	 *
	 * The Game Manager stays the referee (who is on the ball, receptions, interceptions, lives); the trees
	 * only decide where each bot goes and looks. They write their decisions to the blackboard
	 * (football::keys) and the manager hands them to the bots.
	 */
	namespace football
	{
		/** What a stimulus is (ai::Stimulus::Kind). */
		enum StimulusKind : uint32_t
		{
			kBall = 1,
			kPlayer = 2,
			kTeammate = 3,	// blue: the player's team
			kOpponent = 4	// red
		};

		/** Spatial grid tags. */
		enum GridTag : uint32_t
		{
			kTagTeammate = 1,
			kTagOpponent = 2
		};

		/** A team-mate's character (one per run). */
		enum class FriendType : uint8_t
		{
			Plain = 0,		// gets open around his place (the behaviour before types)
			Shield = 1,		// with a defender right behind him: arms out, holds him off with his body
			Darts = 2,		// never still: a new open spot every 1-2 s while marked closely, every 2-3 s otherwise
			Runs = 3,		// picks the most open direction and keeps running that way
			ArmsCrossed = 4	// stands still, arms crossed: he is in a bad spot (a defender is set to steal it)
		};
		constexpr int kFriendTypeCount = 5;

		/** An opponent's character (one per run). */
		enum class EnemyType : uint8_t
		{
			Plain = 0,		// holds the lane, reads the eyes (the behaviour before types)
			SideTrap = 1,	// stands a step to the side of his man, leaving the lane open, and jumps into it the
							// moment the pass is played (quick reactions)
			LaneBlocker = 2,// always on the lane between the passer and his man, but slow: he sees half a second late
			Shadow = 3		// hides behind his man, and steps into the lane at once when the passer looks at him
		};
		constexpr int kEnemyTypeCount = 4;

		const char* ToString(FriendType type);
		const char* ToString(EnemyType type);

		/** A held pose (keys::HeldPose): what the bot's figure shows on top of running. */
		enum class HeldPose : int
		{
			None = 0,
			Shield = 1,		// both arms out to the sides, leaning back into the man behind
			Crossed = 2,	// arms folded across the chest
			Crouch = 3,		// a tackle's wind-up (or a fake one): knees bent, low, leaning in
			Lunge = 4		// the tackle: lunging in, the front leg reaching for the ball
		};

		/** Where an opponent is in a tackle (keys::TacklePhase; BotComponent keeps it for the referee). */
		enum class TacklePhase : int
		{
			None = 0,
			WindUp = 1,		// crouched: the tell. A fake one rises again instead of lunging.
			Lunge = 2,		// the only time he can win the ball
			Recover = 3,	// getting up: slow, cannot tackle
			FakeRise = 4	// the fake crouch rising again
		};

		/**
		 * Opponents' tackles (Game Manager > Tackles). A tackle is a telegraphed attack: a crouch you can
		 * read (and hear: the studs scuff the grass), a short lunge that wins the ball if it reaches it, and
		 * a slow recovery. Two moments trigger one: right after the player receives the ball, if the
		 * opponent is close; and any time the player holding the ball comes too close. He must have seen
		 * the player (perception, not the truth), so a scanned defender coming from behind can be avoided
		 * and an unscanned one cannot. Some crouches are fakes: he crouches and rises again.
		 */
		struct TackleSettings
		{
			bool Enabled = true;
			int FromLevel = 2;					// the first level with tackles (1 = Beginner); ENDLESS always has them
			bool ByType[kEnemyTypeCount] = { true, true, true, true };	// which characters tackle (plain, E1, E2, E3)
			float Chance = 0.6f;				// he goes for it, once per moment (receive / too close)
			float FakeChance = 0.25f;			// of the crouches, this many are fakes
			float OnReceiveDistance = 350.f;	// cm: within this of the player right after he receives
			float ReceiveWindow = 0.6f;			// seconds after receiving that count as "on the receive"
			float CloseDistance = 220.f;		// cm: the player holding the ball comes this close
			float WindUp = 0.55f;				// seconds of crouch on level 1 ...
			float WindUpHardest = 0.38f;		// ... down to this on the last level (never under 0.3)
			float LungeTime = 0.22f;			// seconds the lunge lasts
			float LungeDistance = 230.f;		// cm covered by the lunge
			float Reach = 70.f;					// cm his foot reaches beyond his body
			float Recovery = 0.9f;				// seconds to get up
			float Cooldown = 2.5f;				// seconds before he can tackle again
			bool NeedsToSee = true;				// only if he saw the player within the last quarter second

			/** The wind-up on a level (1-based, of levelCount). */
			float GetWindUp(int level, int levelCount) const;
		};

		/** How sharp the opponents are on one level (and how keen the team-mates are to get open). */
		struct AiProfile
		{
			float ReactionTime = 0.3f;				// s: how far in the past an opponent sees
			float VisionHalfAngle = 65.f;			// degrees either side of where its head points
			float ShoulderCheckInterval = 2.f;		// s between glances at the man behind it
			float ReadTheEyes = 0.4f;				// 0..1: how far it steps into a lane the passer looks down
			float InterceptRange = 700.f;			// cm: how far it leaves its man to cut a pass out
			float GetOpenRadius = 350.f;			// cm: how far team-mates look for space around their place
		};
		/** The defaults for the five levels (Beginner .. Championship). */
		AiProfile GetDefaultProfile(int level);

		/** The phase of play, from the Game Manager's state. */
		enum class Phase : uint8_t
		{
			Idle,			// menu, free play: nobody thinks
			PlayerHasBall,
			BallInPlay,		// the player's pass is travelling
			BotHasBall,
			Returning,		// the pass back is travelling
			GameOver
		};

		/** One bot as the others can know it, plus the layout's instructions for it. */
		struct BotFacts
		{
			uint32_t Id = 0;
			bool Active = false;
			DirectX::XMFLOAT2 Position = {};
			DirectX::XMFLOAT2 Home = {};		// its place in the layout
			int MarkedFriend = -1;				// opponents: the team-mate it marks
			float MarkDistance = 0.f;			// opponents: from its man towards the passer
			float MarkSide = 0.f;				// opponents: sideways from the passing lane
			uint8_t Type = 0;					// FriendType or EnemyType
		};

		/**
		 * The world as the AI may use it this frame. Written by the Game Manager before the agents think,
		 * then only read (by several threads at once), so nothing in it may change while they think.
		 * Opponents decide from their perception (beliefs), not from this truth, except the layout
		 * instructions; team-mates use the truth (they play for you).
		 */
		struct World
		{
			Phase CurrentPhase = Phase::Idle;
			double Time = 0.0;
			bool Moving = false;			// the level lets bots move (not Beginner)
			bool Endless = false;

			uint32_t BallId = 0;
			uint32_t PlayerId = 0;
			DirectX::XMFLOAT3 Ball = {};
			DirectX::XMFLOAT3 BallVelocity = {};
			DirectX::XMFLOAT2 Player = {};

			std::vector<BotFacts> Friends;
			std::vector<BotFacts> Enemies;
			int HolderFriend = -1;
			int HolderEnemy = -1;
			int LastPasserFriend = -1;		// the team-mate who just passed back (his marker steps back in)
			int ReceiverFriend = -1;		// the team-mate the pass in play is for

			// Settings (already scaled for the level)
			float FriendlySpeed = 260.f;
			float EnemySpeed = 300.f;
			float CloseDownSpeedScale = 1.8f;
			float TightMarkDistance = 200.f;
			float EnemyReach = 130.f;
			float MinPassDistance = 800.f;
			float MaxPassDistance = 2600.f;
			AiProfile Profile;

			// ENDLESS: nobody wants to stand near the dead zone (gap = dot(p, ZoneNormal) - ZonePlane).
			bool HasZone = false;
			DirectX::XMFLOAT2 ZoneNormal = { 1.f, 0.f };
			float ZonePlane = 0.f;
			float MinZoneGap = 800.f;
			// Tackles: the settings, how long the current phase has lasted (the player receiving is the
			// start of PlayerHasBall), the level, and a tackle asked for from the inspector.
			TackleSettings Tackles;
			float PhaseTime = 0.f;
			int Level = 1;
			int LevelCount = 5;
			int ForceTackleEnemy = -1;			// this opponent starts a tackle now
			bool ForceFake = false;				// ... a fake one
			// ENDLESS between stands: the band of ground between them (side axis, centre, half width).
			bool HasCorridor = false;
			DirectX::XMFLOAT2 CorridorSide = { 0.f, 1.f };
			float CorridorCentre = 0.f;
			float CorridorHalfWidth = 0.f;

			const BallComponent* BallModel = nullptr;		// its roll maths (const, safe from any thread)
			const ai::StimulusHistory* History = nullptr;	// what the senses look into
			ai::SpatialGrid Grid;							// true positions of all bots

			/** Where the (true) ball's path passes closest to a point, as far as it will still roll. */
			DirectX::XMFLOAT2 PointOnBallPath(const DirectX::XMFLOAT2& location) const;
			float GetZoneGap(const DirectX::XMFLOAT2& p) const;
			/** Whether a point is on the ground the bots may use (not in the zone's margin, not in the stands). */
			bool IsPlayable(const DirectX::XMFLOAT2& p, float margin) const;
		};

		/** Blackboard keys: the trees' outputs (read by the Game Manager) and the agent's identity. */
		namespace keys
		{
			inline constexpr const char* Index = "Index";				// int: its slot in World::Friends / Enemies
			inline constexpr const char* MoveTarget = "MoveTarget";		// float2: go there ...
			inline constexpr const char* MoveSpeed = "MoveSpeed";		// float: ... at this speed; absent: stand
			inline constexpr const char* FaceTarget = "FaceTarget";		// float2: body turns to it when standing
			inline constexpr const char* LookTarget = "LookTarget";		// float2: the head looks at it
			inline constexpr const char* HeldPose = "HeldPose";			// int (HeldPose): set each think it applies
			inline constexpr const char* TacklePhase = "TacklePhase";	// int (TacklePhase): kept while in a tackle
			inline constexpr const char* LungeVelocity = "LungeVelocity";	// float2: during the lunge, his velocity (no acceleration)
		}

		const ai::BehaviorTree& GetOpponentTree();
		const ai::BehaviorTree& GetTeammateTree();

		/**
		 * Gives the agent its tree and identity and forgets everything it knew (a new layout: it has to
		 * look again). seed makes its random choices its own.
		 */
		void ResetAgent(ai::Agent& agent, const ai::BehaviorTree& tree, int index, uint32_t seed, double now);

		/** The reaction time an opponent of that type gets on a level's profile. */
		float GetEnemyReactionTime(EnemyType type, const AiProfile& profile);
	}
}
