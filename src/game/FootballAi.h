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

	namespace ai
	{
		class TreeLibrary;
	}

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
	 *   Before 1-4, while the player has the ball (or it is on its way back to him): if the player has not
	 *   looked at it for a while (SneakAfter on the level, sooner for an E4), and it is close enough, it
	 *   creeps up behind him and pokes the ball away. Caught looking: it freezes and backs off, or, already
	 *   very close, tackles anyway (with the tell). Only one opponent sneaks at a time.
	 *   Alongside, its head: it glances over its shoulder at its man every few seconds (it cannot see him
	 *   while watching the ball, so its belief goes stale), and otherwise watches the ball. While it
	 *   glances away, a pass can get past it: it has not seen it.
	 *   A fake pass it saw it may take for a pass, for a moment (FakePassSettings).
	 * One of them may leave his man and take the player on, with a tree of his own (PresserSettings).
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
							// (with Cuts on: on arriving, or when his marker looks away)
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
			Shadow = 3,		// hides behind his man, and steps into the lane at once when the passer starts charging a kick
			Sneak = 4,		// creeps up to steal the ball as soon as the player stops looking at him (sooner, from
							// further and faster than the others)
			Chaser = 5,		// ENDLESS only, not rolled: comes from behind the player and runs him down (ChaserSettings)
			Presser = 6		// START GAME and FREE PLAY, not rolled: a marker who leaves his man to take the player on,
							// one against one, until the next layout (PresserSettings)
		};
		constexpr int kEnemyTypeCount = 7;
		constexpr int kRolledEnemyTypeCount = 5;	// the characters a layout opponent can be (not Chaser, Presser)

		const char* ToString(FriendType type);
		const char* ToString(EnemyType type);

		/** A held pose (keys::HeldPose): what the bot's figure shows on top of running. */
		enum class HeldPose : int
		{
			None = 0,
			Shield = 1,		// both arms out to the sides, leaning back into the man behind
			Crossed = 2,	// arms folded across the chest
			Crouch = 3,		// a tackle's wind-up (or a fake one): knees bent, low, leaning in
			Lunge = 4,		// the tackle: lunging in, the front leg reaching for the ball
			HandsUp = 5		// both arms up: calling for the ball (an F4 that has woken up)
		};

		/** Where an opponent is in a tackle (keys::TacklePhase; BotComponent keeps it for the referee). */
		enum class TacklePhase : int
		{
			None = 0,
			WindUp = 1,		// crouched: the tell. A fake one rises again instead of lunging.
			Lunge = 2,		// the only time he can win the ball
			Recover = 3,	// getting up: slow, cannot tackle
			FakeRise = 4,	// the fake crouch rising again
			Steal = 5		// a sneak's poke at the ball from behind: the only time it can steal it
		};

		/** Where an opponent is in a sneak (keys::SneakPhase). */
		enum class SneakPhase : int
		{
			None = 0,
			Approach = 1,	// creeping up behind the player (his footsteps can be heard)
			Freeze = 2,		// caught looking (KeepGoingWhenCaught off): stands still, acting casual, then backs off
			Poke = 3,		// close enough: pokes at the ball (TacklePhase::Steal), then gets up
			Charge = 4		// caught looking: runs straight at the player, then tackles (with the tell)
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
			bool ByType[kEnemyTypeCount] = { true, true, true, true, true, true, true };	// which characters tackle (plain, E1 .. E4, chaser, presser)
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

		/**
		 * Opponents sneaking up to steal the ball (AI Manager > Sneak and steal). An opponent the player
		 * has not looked at for a while (AiProfile::SneakAfter on the level; an E4 sooner) creeps up behind
		 * him and pokes the ball away. What it goes by is its own perception: it saw the player looking
		 * elsewhere, a reaction time ago. The warning is its footsteps, heard from where it is; the counter
		 * is to look. Caught looking, it freezes and backs off, or, already within CommitDistance, tackles
		 * anyway (the ordinary tackle, tell and all). The referee is fair: a poke the player is looking at
		 * misses (SeenStealsFail), whatever the opponent believed.
		 */
		struct SneakSettings
		{
			bool Enabled = true;
			float Range = 1000.f;				// cm: it only tries from within this of the player
			float LookedAtAngle = 45.f;			// degrees: the player's view this close to it counts as looking at it
			float SpeedScale = 1.15f;			// of the opponents' speed, creeping up
			float CommitDistance = 200.f;		// cm: caught closer than this, it tackles at once (with the tell)
			bool KeepGoingWhenCaught = true;	// caught further away, it charges at the player and tackles anyway (off: freezes)
			float ChargeSpeedScale = 1.3f;		// of the opponents' speed, charging once caught (E4: x E4SpeedScale too)
			float ChargeTime = 3.f;				// seconds it charges before it gives up
			float PokeFrom = 140.f;				// cm from the player: it pokes at the ball
			float PokeTime = 0.18f;				// seconds the poke lasts ...
			float PokeDistance = 70.f;			// ... and how far it carries it
			float Reach = 90.f;					// cm its foot reaches beyond its body in the poke
			float Recovery = 0.5f;				// seconds to get up after a poke
			float FreezeTime = 0.7f;			// seconds it stands still when caught further away (KeepGoingWhenCaught off)
			float Cooldown = 5.f;				// seconds before it tries again
			bool SeenStealsFail = true;			// a poke the player is looking at misses: he shields the ball
			bool Footsteps = true;				// its steps can be heard while it creeps up
			float FootstepVolume = 0.7f;		// 0..1
			// E4 (EnemyType::Sneak), on every level where the bots move, ENDLESS included
			float E4After = 1.2f;				// seconds not looked at before it goes
			float E4RangeScale = 1.5f;			// its Range is this much longer ...
			float E4SpeedScale = 1.25f;			// ... it is this much faster ...
			float E4CooldownScale = 0.5f;		// ... and ready again this much sooner
		};

		/**
		 * Enemy team rules (AI Manager > Enemy team rules): what the opponents do as a team, decided
		 * once a frame before they think (TeamRules.h) and handed to them as orders.
		 *   Cover the gaps       when a marker leaves his man (sneaking, tackling), all the others become
		 *                        one team: n team-mates round the player (in order, the widest gap left
		 *                        out) have n-1 gaps between neighbours, one per opponent left. Each takes
		 *                        a gap and stands in its middle, leaned away from the team-mate behind
		 *                        the player's back: GapLean, x GapLeanFalloff per gap further from him
		 *   One attack at a time at most one opponent sneaks or tackles; a second one that starts in
		 *                        the same moment stands down (his crouch becomes a fake)
		 *   Swap marks           two markers whose men have crossed hand them over instead of chasing
		 *                        across each other
		 */
		struct TeamRulesSettings
		{
			int FromLevel = 2;					// the first level they play as a team (1 = Beginner); ENDLESS always
			bool CoverFreeMan = true;			// Cover the gaps
			float GapLean = 150.f;				// cm off the middle of the gap, away from the team-mate behind the player
			float GapLeanFalloff = 1.f;			// x per gap further from him (1: every gap the same; less: the far ones nearer the middle)
			bool OneAttackAtATime = true;
			bool SwapMarks = true;
			float SwapGain = 300.f;				// cm the two markers must save between them (no swapping back and forth)
			float SwapEvery = 0.5f;				// seconds between looks for a swap
			bool SwitchOnCross = true;			// two markers close together whose men are on a crossing run together swap men (once a run) ...
			float SwitchWithin = 400.f;			// cm: ... when the two markers are this close
			float HoldUntilWithin = 300.f;		// cm: then each stands his ground until his new man is this near (or the run ends)
		};

		/**
		 * Team-mates cutting into space (AI Manager > Team-mates: cuts). A plain team-mate or an F2 whose
		 * marker has been watching him runs for open space the moment the marker looks away (after the
		 * team-mate's reaction time), instead of changing his mind on a timer. Off: as before (a new spot
		 * on a timer, whoever is looking).
		 */
		struct CutSettings
		{
			bool Enabled = true;
			float MarkerWithin = 800.f;		// cm: a marker further away than this does not count
			float MinWatched = 0.15f;		// s his marker must have watched him (a look sweeping past does not count)
			float SpeedScale = 1.15f;		// x the team's speed, cutting (an opponent catching up sprints at up to 1 + CatchUpSprint)
			float Cooldown = 2.5f;			// s between one team-mate's cuts (a run, then a breath)
			float WaitAtSpotMin = 0.8f;		// s an F2 stands at a spot he got to before going again ...
			float WaitAtSpotMax = 1.6f;		// ... at random up to this
			float AwayFromMarker = 0.5f;	// how much a spot far from his marker counts (x its distance, in the spot score)
			float MaxTime = 2.f;			// s: a cut not there by then ends
		};

		/**
		 * Listening (AI Manager > Listening): a marker who is not watching his man still hears him go.
		 * When a team-mate starts a run, stops, or turns sharply, the opponent marking him (the nearest,
		 * if several) is told Delay later where he is and which way he is going, roughly (PositionError,
		 * AngleError). Until he next sees him, his guess runs on from that for GuessAhead instead of from
		 * the last sighting, so he stops following a run his man has turned out of. While the man keeps on
		 * the same run he is told again every RepeatEvery (at once), so the guess does not trail him.
		 */
		struct ListenSettings
		{
			bool Enabled = true;
			float Delay = 0.5f;				// s after the change of run
			float AngleError = 30.f;		// degrees either way, at random
			float PositionError = 100.f;	// cm, at random
			float GuessAhead = 0.4f;		// s the heard run is carried on
			float RepeatEvery = 0.5f;		// s: while his man keeps running, told again this often (0: only changes of run)
			float RunSpeed = 150.f;			// cm/s: faster than this is running (slower: standing)
			float TurnAngle = 60.f;			// degrees: a turn this sharp while running counts as a new run
		};

		/**
		 * Crossing runs (AI Manager > Team-mates: crossing runs): two team-mates close to each other may
		 * cross: each sets off towards the other (keeping to his right, PassApart between their lines),
		 * and keeps running that way, through and past him, for RunTime; Cooldown after that, either
		 * may cross again. They take each other's area. Their markers have to sort out who takes whom (Enemy team
		 * rules > Swap marks).
		 * Plain team-mates, F1s and F2s, while the player has the ball, on levels where they move.
		 */
		struct CrossSettings
		{
			bool Enabled = true;
			float Within = 1000.f;			// cm: two team-mates this close may cross
			float Chance = 0.15f;			// 0..1, each check, for each pair close enough
			float CheckEvery = 1.f;			// s
			float RunTime = 3.f;			// s a crossing run lasts
			float Cooldown = 3.f;			// s after a run before either may cross again
			float SpeedScale = 1.1f;		// x the team's speed
			float PassApart = 140.f;		// cm between their two lines: they pass shoulder to shoulder, not into each other
		};

		/**
		 * How opponents run to where they mark (AI Manager > Marking). Off, as before: full speed until 80
		 * cm off the spot, which a sprinting marker cannot stop in, so he runs on past it and comes back.
		 */
		struct MarkingSettings
		{
			bool BrakeInTime = true;	// an opponent slows down early enough to stop on his spot (every move he makes)
		};

		/**
		 * One character's settings (AI Manager > Characters): whether layouts use it, and how fast and how
		 * quick to react it is compared with the rest of its team. Speed scales every move it makes (the
		 * team's speed grows with the passes played); reaction scales the level's reaction time for an
		 * opponent, or the team-mates' 0.15 s.
		 */
		struct CharacterSettings
		{
			bool Spawn = true;			// layouts roll this character (with Characters on)
			float SpeedScale = 1.f;		// x the team's speed
			float ReactionScale = 1.f;	// x the reaction time (level's for opponents, 0.15 s for team-mates)
			float ReactionMin = 0.f;	// s: never quicker than this
		};

		/** The defaults: plain is not rolled while characters are on; E1 and E3 react twice as fast, E2 at least 0.5 s late. */
		CharacterSettings GetDefaultCharacter(bool opponent, int type);

		/**
		 * F4 waking up (AI Manager > Characters > F4): after a random time from the layout, the team-mate
		 * with his arms crossed puts both hands up and runs into space: the direction whose point
		 * LookAhead away is furthest from the three opponents nearest to him (re-chosen every Repick
		 * seconds, kept unless another is clearly better). He runs until the next layout. Not on a level
		 * where nobody moves.
		 */
		struct ArmsCrossedSettings
		{
			bool WakesUp = true;
			float WakeAfterMin = 1.5f;	// s from the layout
			float WakeAfterMax = 4.f;
			float RunSpeedScale = 1.2f;	// x the team-mates' speed (on top of his character speed)
			float LookAhead = 400.f;	// cm: how far ahead a direction is judged
			float Repick = 0.5f;		// s between new choices of direction
		};

		/**
		 * The ENDLESS chaser (AI Manager > Characters > Chaser): one opponent at a time comes from behind
		 * the player and runs him down. It appears SpawnDistanceMin..Max behind him (never behind the dead
		 * zone), runs at Speed, and when it gets close while he has the ball it tackles, the ordinary
		 * tackle with its crouch and studs (Tackles), always, never a fake. After the tackle, or when it
		 * has fallen GiveUpDistance behind, it is gone, and the next one is due RespawnDelayMin..Max later.
		 */
		struct ChaserSettings
		{
			bool Spawn = true;
			int AfterPasses = 0;				// passes completed in the run before the first one comes (0: from the start)
			float Chance = 1.f;					// that one comes when it is due; if not, the next is due after another delay
			float Speed = 650.f;				// cm/s (the player walks at 600, dashes at 1200)
			float SpawnDistanceMin = 1500.f;	// cm behind the player
			float SpawnDistanceMax = 3000.f;
			float RespawnDelayMin = 3.f;		// s; also before the first one of a run
			float RespawnDelayMax = 8.f;
			float GiveUpDistance = 5000.f;		// cm behind him: gone
			float ReactionScale = 1.f;			// x the level's reaction time
		};

		/**
		 * The presser (AI Manager > Characters > Presser): in START GAME and FREE PLAY, once the player has
		 * completed AfterPasses passes in the run, an opponent takes him on, one against one. He is not
		 * placed near him: when a team-mate passes back to the player, the opponent marking that team-mate
		 * leaves him and runs at the player; or, when that one is too far off to get there in time
		 * (MarkerWithin), the opponent nearest to the player. The man he leaves is free, so he does not run
		 * straight: he runs into the line of the pass to that man and comes down it (BlockPass). To where
		 * that man will be: as he sets off he looks back over his shoulder at him for WatchFor, reads from
		 * it which way and how fast he is moving, and takes that PredictAhead on; every LookBackEvery he looks
		 * again. While he looks back he does not see what the player does.
		 * StandOff away he stops running and faces up to him, still in the way of that pass until somebody
		 * else is, then stepping into the pass he looks at (as far as the level reads eyes), until his moment
		 * comes: after TackleAfterMin..Max, or at once when he sees the player start charging a kick. Then the
		 * ordinary tackle (Tackles: crouch, lunge, getting up). A fake pass can send him the wrong way. He
		 * keeps at it until the next layout.
		 *
		 * The others meanwhile (TeamRules): one fewer than the men they mark, so they change men, everybody
		 * shifting over with as little running as possible, and one of them takes two: a pair far from the
		 * player and near each other. He stands between the two, Lean of the way to the one who needs him
		 * more: the one with fewer other opponents near the pass to him (within LaneAngle of it, seen from
		 * the player, and LaneDistance of its line), or, the same number for both, the one the player looks nearer to.
		 */
		struct PresserSettings
		{
			bool Enabled = true;
			int AfterPasses = 10;			// passes completed in the run before the first one comes (0: from the first pass back)
			float Chance = 1.f;				// 0..1, each pass back from then on
			float MarkerWithin = 2000.f;	// cm: the marker of the man who passed back goes if he is this close to the player,
											// else the opponent nearest to the player (0: always the nearest)
			float Speed = 700.f;			// cm/s (the player walks at 600, dashes at 1200)
			float ReactionScale = 1.f;		// x the level's reaction time
			float ReactionMin = 0.f;		// s: never quicker than this
			float StandOff = 200.f;			// cm from the player: here he stops running and faces up to him
			float TackleAfterMin = 0.3f;	// s facing up to him before he goes in, at random between this ...
			float TackleAfterMax = 0.9f;	// ... and this
			bool GoesOnCharge = true;		// ... or the moment he sees the player start charging a kick
			float FakeCrouch = 0.15f;		// this share of his crouches are fakes
			float FallsForFake = 0.75f;		// 0..1: his chance of falling for the player's fake pass
			// The man he left, who is free until somebody else has him
			float BlockPass = 1.f;			// 0..1: how far he bends his run into the line of the pass to that man (0: straight at the player)
			float WatchFor = 0.3f;			// s he watches that man when he looks back at him (the first time as he sets off): what he
											// goes by is how the man moved in this time (0: he never looks back)
			float PredictAhead = 0.6f;		// s he takes that movement on: he blocks the pass to where the man will be then
			float LookBackEvery = 0.8f;		// s until he looks again (0: only as he sets off)
			// The others while he is at it
			bool OthersShift = true;		// off: they keep their men (and cover the gaps, if Enemy team rules say so)
			float ViewCone = 100.f;			// degrees, the whole cone round where the player looks (the screen shows about 90): the two
											// men that one of them marks are picked outside it, if they can be (0: seen or not)
			float ShiftSpeedScale = 1.3f;	// they run up to this much faster to a new man (from 4.5 m off; not within 1.5 m)
			float LaneAngle = 20.f;			// degrees off the pass to a man, seen from the player: an opponent within this ...
			float LaneDistance = 500.f;		// ... and this many cm of the line of that pass counts as near it
			float Lean = 0.75f;				// where the one with two men stands: 0.5 the middle, 1 on the one he leans to
			float LeanEvery = 0.3f;			// s between his looks at which one that is
		};

		/**
		 * The player's fake pass (right mouse while charging a kick; AI Manager > Fake pass). An opponent
		 * who is looking when it happens sees it a reaction time later, and may take it for the real thing:
		 * he goes to cut it out, as he would a pass (or, near the player, jumps in front of it), until he sees the
		 * ball is still there. One who is glancing at his man does not see it. A lunge he was crouching for
		 * goes the way of the fake. The E3 is out of hiding already (he steps out when the charge starts).
		 * They learn: each fake on the same ball makes the next one work less often, and the E3 and the
		 * presser trust the next charge less.
		 */
		struct FakePassSettings
		{
			bool Enabled = true;		// off: a fake only calls the kick off
			float Chance = 0.7f;		// 0..1: an opponent who saw it falls for it (the presser: PresserSettings::FallsForFake)
			float AgainScale = 0.5f;	// x this for every fake before it on the same ball: they learn (1: they never do)
			float FooledMin = 0.6f;		// s he goes for it before he sees through it, at random between this ...
			float FooledMax = 1.1f;		// ... and this
		};

		/** The player's last fake pass, as it happened. */
		struct FakePass
		{
			int Count = 0;							// fakes so far: a new number is a new fake
			int OnThisBall = 0;						// ... since the ball came to him
			double Time = -1.0e9;
			DirectX::XMFLOAT2 From = {};			// where the ball lay
			DirectX::XMFLOAT2 Velocity = {};		// the pass it looked like, cm/s along the ground
		};

		/**
		 * Bots with the numbers of real players (AI Manager > Premier League data; the numbers and their
		 * sources: LeagueData.h). From FromLevel on every bot is somebody for the run: he gets a player's top
		 * speed (for the line he plays in) or reaction time, picked at random from what was measured on
		 * Premier League players. Which of the two is random as well (OnePerBot): one is quick on his feet, the next
		 * one sees things as late as people do, and for the rest they are what the level makes them.
		 */
		struct LeagueSettings
		{
			int FromLevel = 5;			// below this level nobody has them (1: on every level; ENDLESS is level 5)
			bool OnePerBot = true;		// one of the two, at random (off: every bot has both)
			// The top speed: he runs faster or slower than the others by as much as it is off the average, an opponent
			// cutting out a pass sprints flat out, and he never runs faster. Without: the Game Manager's speeds.
			bool TopSpeed = true;
			// The reaction time: in place of the level's, or a team-mate's 0.15 s. Not for the presser: with a human
			// one half of the passes into the run of the man he left get past him (his: x the level's).
			bool ReactionTime = true;
			float Spread = 1.f;			// how much they differ: 1 as measured, 0 all the same, 2 twice as much

			/** No opponent goes by his level's reaction time any more (but the presser). */
			bool ReplacesReactionTime() const { return ReactionTime && !(OnePerBot && TopSpeed); }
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
			float SneakAfter = 0.f;					// s not looked at before an opponent sneaks up to steal (0: never; E4: SneakSettings)
			float ReactUnseenWithin = 350.f;		// cm: this close to a pass's path an opponent reacts without seeing it (0: only by sight)
			float VisionRange = 5000.f;				// cm: how far every bot sees (inside its cone)
			float HeadTurnRate = 420.f;				// degrees/s an opponent turns his head (a glance, the ball)
			float PredictManFor = 0.f;				// s: how far ahead an opponent guesses where his man has gone (0: marks where he last saw him)
			float GlanceWhenUnsure = 0.f;			// cm: he glances back early once his man could be this far from where he saw him (0: only on the clock)
			float CatchUpSprint = 0.f;				// a marker 1.5-4.5 m off his spot runs up to (1 + this) x his speed to get back
			float GlanceMin = 0.35f;				// s a glance at him lasts: at random between this ...
			float GlanceMax = 0.55f;				// ... and this (with a memory, up to 0.4 s more until he has seen which way his man runs)
			// Marking distances, from the spot he marks from (not from his man): the catch-up sprint starts
			// CatchUpFrom off it and is flat out from CatchUpFull; SlowFrom > 0 starts slowing down at least
			// that far out, however slowly he runs (0: only as early as his speed needs, Markers brake in time).
			float CatchUpFrom = 150.f;				// cm
			float CatchUpFull = 450.f;				// cm
			float SlowFrom = 0.f;					// cm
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
			float LookYaw = 0.f;				// degrees: where its head points
			DirectX::XMFLOAT2 Velocity = {};	// cm/s
			float TopSpeed = 0.f;				// cm/s, his own (LeagueSettings; 0: not in use)
			// Opponents: orders from the enemy team rules (TeamRules)
			int CoverFriend = -1;				// covering a gap (team): the team-mate he leans towards ...
			DirectX::XMFLOAT2 CoverSpot = {};	// ... and where he stands
			int CoverOther = -1;				// marking two (one of them presses the player): the other one, not leaned to
			int CoverCrowd = 0;					// ... how many of his team are near the pass to the one he leans to ...
			int CoverOtherCrowd = 0;			// ... and to the other one
			bool Hold = false;					// switched on a crossing run: stands at HoldSpot until his new man comes near
			DirectX::XMFLOAT2 HoldSpot = {};
			bool StandDown = false;				// another started an attack at the same moment: stop
			bool Ordered = false;				// the AI debugger moves his legs (ai::DebugOrder): he starts no attack
			int LeftFriend = -1;				// the presser: the team-mate he left to come (-1: none)
			bool LeftCovered = false;			// ... another opponent is in the way of the pass to that man by now
			// Opponents: what they last heard of a team-mate's run (Listening)
			int HeardFriend = -1;
			double HeardTime = -1.0e9;
			DirectX::XMFLOAT2 HeardPosition = {};
			DirectX::XMFLOAT2 HeardVelocity = {};
			// Team-mates: a crossing run with another (CrossSettings)
			int CrossWith = -1;
			DirectX::XMFLOAT2 CrossDirection = {};	// unit: the way he runs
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
			bool PlayerCharging = false;	// the player is holding the kick, charging its power
			float PlayerChargingFor = -1.f;	// ... for this many seconds (below 0: he is not)
			FakePass Fake;					// his last fake pass
			std::vector<BotFacts> Friends;
			std::vector<BotFacts> Enemies;
			int HolderFriend = -1;
			int HolderEnemy = -1;
			int LastPasserFriend = -1;		// the team-mate who just passed back (his marker steps back in)
			int ReceiverFriend = -1;		// the team-mate the pass in play is for

			// Settings (already scaled for the level)
			float FriendlySpeed = 260.f;
			float EnemySpeed = 300.f;
			float EnemyPace = 1.f;			// x every speed of the opponents, a sprint included (the player's upgrades)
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
			// Sneaks: the settings, who was sneaking last frame (one at a time), and one asked for.
			SneakSettings Sneak;
			CutSettings Cuts;
			TeamRulesSettings TeamRules;
			ListenSettings Listen;
			CrossSettings Cross;
			bool TeamRulesOn = false;			// on this level
			int AttackingEnemy = -1;			// the one opponent sneaking or tackling (last frame), with one attack at a time
			ArmsCrossedSettings ArmsCrossed;
			ChaserSettings Chaser;
			PresserSettings Presser;
			int PressingEnemy = -1;				// the opponent taking the player on (his Type is Presser), -1: none
			FakePassSettings FakePasses;
			int SneakingEnemy = -1;
			int ForceSneakEnemy = -1;			// this opponent starts sneaking now (while the player has the ball)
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
			// The AI debugger's (NoteForDebugger): not acted on.
			inline constexpr const char* DebugTeamState = "Debug.TeamState";		// int: 0 marking, 1 covering, 2 just switched, 3 attacking / stood down, 4 crossing, 5 cutting
			inline constexpr const char* DebugMan = "Debug.Man";					// float2: his man, really
			inline constexpr const char* DebugMan2 = "Debug.Man2";					// float2: the other one, when he has two
			inline constexpr const char* DebugGuessMan = "Debug.GuessMan";			// float2: where he believes his man is
			inline constexpr const char* DebugGuessPlayer = "Debug.GuessPlayer";	// float2: where he believes the player is
			inline constexpr const char* DebugMarker = "Debug.Marker";				// float2: (team-mate) the opponent marking him
			inline constexpr const char* DebugMarkerWatching = "Debug.MarkerWatching";	// bool: ... looking at him
			inline constexpr const char* SlowFrom = "SlowFrom";			// float cm: ... slowing down from at least this far out (marking)
			inline constexpr const char* FaceTarget = "FaceTarget";		// float2: body turns to it when standing
			inline constexpr const char* FaceWhileMoving = "FaceWhileMoving";	// bool: ... and while moving (side steps, backwards)
			inline constexpr const char* LookTarget = "LookTarget";		// float2: the head looks at it
			inline constexpr const char* HeldPose = "HeldPose";			// int (HeldPose): set each think it applies
			inline constexpr const char* TacklePhase = "TacklePhase";	// int (TacklePhase): kept while in a tackle
			inline constexpr const char* LungeVelocity = "LungeVelocity";	// float2: during the lunge, his velocity (no acceleration)
			inline constexpr const char* SneakPhase = "SneakPhase";		// int (SneakPhase): kept while sneaking
			inline constexpr const char* LookedAtMeAt = "LookedAtMeAt";	// float: when it last saw the player looking at it
			inline constexpr const char* HeardPassAt = "HeardPassAt";	// float: the kick time of the pass it reacted to unseen
			inline constexpr const char* FooledUntil = "FooledUntil";	// float: until then it goes for a fake pass
		}

		// The trees, by name in the ai::TreeLibrary (the behaviour tree editor lists them by these names).
		inline constexpr const char* kOpponentTree = "Opponent";	// defenders: every opponent on the layout
		inline constexpr const char* kTeammateTree = "Team-mate";
		inline constexpr const char* kChaserTree = "Chaser";		// the ENDLESS chaser, a role of its own
		inline constexpr const char* kPresserTree = "Presser";		// the opponent taking the player on, while he does

		/**
		 * Registers every condition and action by name, and the four trees as written in code (the
		 * defaults), in the library. The game calls it once at start-up, before loading tree files.
		 */
		void RegisterAi(ai::TreeLibrary& library);

		/** The trees in use (the default, or one loaded from a file or applied in the editor). */
		const ai::BehaviorTree& GetOpponentTree();
		const ai::BehaviorTree& GetTeammateTree();
		const ai::BehaviorTree& GetChaserTree();
		const ai::BehaviorTree& GetPresserTree();

		/**
		 * Gives the agent its tree and identity and forgets everything it knew (a new layout: it has to
		 * look again). seed makes its random choices its own.
		 */
		void ResetAgent(ai::Agent& agent, const ai::BehaviorTree& tree, int index, uint32_t seed, double now);

		/**
		 * After it thinks: notes for the AI debugger, which it does not act on. agent.DebugNote: its
		 * part in the team (marking whom, covering a gap, switched, the team's attacker, stood down;
		 * crossing, cutting). Board keys (read by the debugger, keys::Debug...): opponents the guess of
		 * their man and of the player, their man really; team-mates the opponent marking them and
		 * whether he is watching.
		 */
		void NoteForDebugger(ai::Agent& agent, const World& world, double now, bool opponent);

		/** The reaction time an opponent of that type gets on a level's profile. */
		/** A character's reaction time: base (the level's, or the team-mates' 0.15 s) scaled, at least its minimum. */
		float GetReactionTime(const CharacterSettings& character, float base);
	}
}
