#pragma once

#include "core/JsonFwd.h"
#include "ai/Perception.h"
#include "game/BallComponent.h"
#include "game/EndlessDirector.h"
#include "game/FootballAi.h"
#include "game/Formation.h"
#include "game/TeamRules.h"
#include "game/Upgrades.h"
#include "scene/Component.h"
#include "scene/GameObject.h"

#include <DirectXMath.h>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ge
{
	class AiManagerComponent;
	class BotComponent;
	class DeadZoneComponent;
	class PlayerComponent;
	class Scene;

	/** The messages the drill flashes up (EFootballDrillMessage). The HUD turns them into text. */
	enum class DrillMessage : uint8_t
	{
		None,
		Go,
		TooSlow,
		Intercepted,
		NobodyGotIt,
		PassCompleted,
		CaughtByZone,		// ENDLESS: the player touched the dead zone
		Tackled,			// an opponent's tackle won the ball
		TackledFromBehind,	// ... one he was not looking at
		Stolen				// an opponent crept up behind him and poked it away
	};

	/** Everything the HUD needs to draw (FFootballDrillHudState). Rebuilt by the manager every frame. */
	struct DrillHudState
	{
		bool Active = false;			// the drill is running (not the menu)
		bool FreePlay = false;			// this run is FREE PLAY (the drill with its own level, lives and clock)
		bool GameOver = false;
		int Level = 0;					// counting from 0
		bool EndlessLevel = false;		// the last level, which never ends
		int LivesLeft = 3;
		int MaxLives = 3;
		int PassesPlayed = 0;
		int PassesCompleted = 0;

		/** The player has the ball and the clock is running. */
		bool OnTheClock = false;
		float DecisionTimeLeft = 0.f;
		float DecisionTimeTotal = 0.f;

		// ENDLESS
		bool EndlessRun = false;		// an ENDLESS run (the drill plus the dead zone)
		float DistanceMeters = 0.f;		// furthest the player has got along the run direction
		float ZoneGapMeters = 0.f;		// how far behind him the dead zone is
		bool CaughtByZone = false;		// the run ended in the zone (not out of lives)

		int UpgradeIn = 0;				// passes to complete until the next upgrade (0: none to come)

		DrillMessage ResultMessage = DrillMessage::None;
		int ResultLivesLeft = -1;		// 0 or more: the message also says how many lives are left
		DirectX::XMFLOAT3 ResultColor = { 1.f, 1.f, 1.f };
		float ResultMessageTimeLeft = 0.f;
	};

	/**
	 * Runs ScanPass - the engine port of AFootballDrillManager from the UE project. Put one in the
	 * scene (GameObject > Game Manager) and fill its slots:
	 *
	 *   Ball                   the football
	 *   Friendly bot template  a bot in the scene that the team-mates are copied from (blue)
	 *   Enemy bot template     a bot in the scene that the opponents are copied from (red)
	 *
	 * Play spawns the teams and the player (first person, where the ball is) and opens the main menu.
	 *
	 * The drill (unchanged from ScanPass): you pass, a team-mate (blue) who gets to the ball passes it
	 * back, the ball stops at your feet, and you pass again. Every reception puts everybody else in a
	 * new place, so the picture you scanned a second ago is out of date and you have to look again.
	 * Three lives: a pass nobody reaches, a pass an opponent (red) cuts out, or holding on to the ball
	 * for too long costs one. Five levels of BallsPerLevel passes; the fifth never ends.
	 *   Level 1  Beginner      nobody moves; one opponent fewer than team-mates, so one is free.
	 *   Level 2  Amateur       everybody moves: team-mates drift, opponents mark them and chase passes.
	 *   Level 3  Semi-Pro      the same, faster.
	 *   Level 4  Professional  one more opponent: everyone is marked, all tightly except one.
	 *   Level 5  Championship  endless; the bots get quicker and the time on the ball shrinks.
	 *
	 * The bots think for themselves (game/FootballAi: behaviour trees, on the job system): opponents
	 * cut out passes they have seen, close down, hold the passing lanes from what they believe, read the
	 * passer's eyes, check their shoulders, tackle, and sneak up on a player who ignores them; team-mates
	 * move into space. How they think (each level's profile, characters, tackles, sneaks) is set on the
	 * AI Manager object (game/AiManager); without one, the defaults. The manager is the referee: it lays
	 * the bots out, decides receptions, interceptions, tackles and steals (an opponent only cuts out a
	 * ball it is aware of), and counts lives.
	 *
	 * Free play: the same drill to practise in, with its own start level, lives and time on the ball
	 * (FreePlayLevel, FreePlayLives, FreePlayTime).
	 *
	 * After a number of passes an opponent takes the player on, one against one, while the others share
	 * out his man (AI Manager > Characters > Presser). Not in ENDLESS: the chaser is its own.
	 *
	 * On level 5 and in ENDLESS the run gets harder and the player better, a little at a time: every few
	 * rounds the AI director turns the opponents up where he is weakest (EndlessDirector), and every few
	 * passes completed he picks one of three upgrades (Upgrades). Both are for the run only.
	 *
	 * ENDLESS (an engine addition, not in the UE game): the same drill on a field that never ends,
	 * with the dead zone (DeadZone slot) following at a constant speed from behind. Team-mates stand in
	 * front (EndlessSpreadHalfAngle around the run direction) and their places move forward with the
	 * zone; return passes are played to where the player will be. Touching the zone ends the run at
	 * once; the score is the distance.
	 *
	 * Slots hold object ids, not pointers: the editor copies the whole scene when Play starts and back
	 * when it stops, and ids are what stays the same in the copies (and in saved files).
	 */
	class GameManagerComponent final : public Component
	{
	public:
		/** AFootballDrillManager::EDrillState */
		enum class State : uint8_t
		{
			NotStarted,		// edit mode, or the setup is incomplete
			InMenu,			// waiting for the main menu
			PlayerHasBall,	// on the clock
			BallInPlay,		// the player's pass is travelling
			BotHasBall,		// a bot controls it before passing back
			Returning,		// the pass back is travelling
			GameOver
		};

		const char* GetTypeName() const override { return "Game Manager"; }
		std::unique_ptr<Component> Clone() const override { return std::make_unique<GameManagerComponent>(*this); }

		void OnBeginPlay() override;
		void OnEndPlay() override;
		void Update(float deltaSeconds) override;
		void OnValidate() override;
		void Save(Json& out, const SerializationContext& context) const override;
		void Load(const Json& in, const SerializationContext& context) override;

		/** What is missing before the game can start (empty when ready). The editor shows it next to Play. */
		std::string GetSetupProblem() const;

		// ---- The menus (the HUD calls these) ----

		/** Play mode has started and everything was spawned. */
		bool IsReady() const { return m_State != State::NotStarted; }
		bool IsWaitingInMenu() const { return m_State == State::InMenu; }
		State GetState() const { return m_State; }

		/** START GAME: a fresh run. */
		void StartFromMenu();
		/** ENDLESS: a fresh run with the dead zone behind the player, along the way he faces. */
		void StartEndless();
		bool IsEndlessRun() const { return m_Endless && m_State != State::InMenu && m_State != State::NotStarted; }
		/** The field never ends: an ENDLESS run. */
		bool IsEndlessField() const { return IsEndlessRun(); }
		/** The dead zone in the slot, or null. */
		DeadZoneComponent* GetDeadZone() const;
		/**
		 * On the endless field between stands: the band of ground between their fronts, as a unit side
		 * axis (across the stands) and the band's centre and half width along it. False when the field
		 * is not endless or not between stands (then it is open on every side).
		 */
		bool GetEndlessCorridor(DirectX::XMFLOAT2& side, float& centre, float& halfWidth) const;
		/** During an ENDLESS run: the run's compass direction in degrees (0 = +X), for the sun (SkySettings). */
		bool GetRunHeading(float& degrees) const;
		/** Counts up whenever a run starts, so the grass can forget the last one's footprints. */
		int GetRunNumber() const { return m_RunNumber; }
		/** FREE PLAY: START GAME's drill from FreePlayLevel, with FreePlayLives and FreePlayTime. */
		void StartFreePlay();
		/** Back to the main menu: the run ends, everything waits. */
		void ReturnToMenu();
		/** A fresh run: lives, level and passes back to the start (StartLevel), new layout. */
		void RestartDrill();

		/** Called by the player's kick (PlayerComponent::OnKicked). */
		void HandlePlayerKick(float powerScale);
		/** Called by his fake one (PlayerComponent::OnFaked) with the velocity it would have had. */
		void HandlePlayerFake(const DirectX::XMFLOAT3& velocity);

		/** The spawned player (play mode), or null. */
		PlayerComponent* GetPlayer() const;
		const DrillHudState& GetHudState() const { return m_Hud; }

		// ---- Difficulty ----
		int GetLevel() const;					// counting from 0, capped at the endless level
		bool IsEndlessLevel() const { return GetLevel() >= NumLevels - 1; }
		static const char* GetLevelName(int level);
		int GetLivesLeft() const { return m_LivesLeft; }
		int GetPassesPlayed() const { return m_PassesPlayed; }
		int GetPassesCompleted() const { return m_PassesCompleted; }
		float GetDecisionTime() const;			// seconds allowed on the ball at the current pass count

		// ---- Slots ----
		GameObject::Id Ball = GameObject::kInvalidId;
		GameObject::Id FriendlyBotTemplate = GameObject::kInvalidId;
		GameObject::Id EnemyBotTemplate = GameObject::kInvalidId;
		GameObject::Id DeadZone = GameObject::kInvalidId;	// ENDLESS only

		// ---- Drill (AFootballDrillManager's defaults) ----
		int BallsPerLevel = 10;
		int NumLevels = 5;
		int NumLives = 3;
		int StartLevel = 1;					// engine addition, for testing the later levels (1 .. NumLevels)
		int EndlessStartLevel = 5;
		// FREE PLAY: the same drill, to practise in.
		int FreePlayLevel = 5;
		int FreePlayLives = 1000;
		float FreePlayTime = 1000.f;		// s on the ball for every pass; it does not shrink
		bool HideSceneBots = true;			// hide the bots placed in the editor (the templates too) while playing
		bool StartInMenu = true;			// open on the main menu; off: straight into the drill
		bool StartOnCentreSpot = true;		// START GAME and ENDLESS put the player on the centre spot, facing along the pitch (+X)
		// START GAME and FREE PLAY: the player picks a place in a 4-3-3 before the game (see Formation.h),
		// and the team-mates stand in the places round his, most of them in his own line. Off: the old
		// layout round the centre spot (Teams and layout).
		bool UseFormation = true;
		int PlayerPlace = 5;				// 0..9: LB LCB RCB RB LM CM RM LW ST RW; the menu starts on it
		float FormationJitter = 250.f;		// cm: up to this far from the exact place, along and across the pitch
		float FormationMaxDistance = 6000.f;	// cm: anyone further from the player is brought in to this
		// START GAME: before the bots take new places, the player (with the ball and the bot who has it) is
		// moved back to the centre spot (or his place), all by the same offset, so the new places are never in the stands.
		bool RecentreOnLayout = true;
		float RecentreBeyond = 0.f;			// cm from the centre spot; nearer than this he is left where he is

		// Clock: DecisionTimeStart until ClockShrinkStartPass passes, then down to Mid by ClockMidPass and Min by ClockMinPass.
		float DecisionTimeStart = 3.f;
		float DecisionTimeMid = 2.f;
		float DecisionTimeMin = 1.f;
		int ClockShrinkStartPass = 40;
		int ClockMidPass = 100;
		int ClockMinPass = 200;

		// Teams: START GAME and FREE PLAY ...
		int NumTeammates = 6;				// one per zone (see ZoneLayout)
		int NumOpponents = 5;				// one more joins on level 4; never more than there are team-mates
		// ... and ENDLESS
		int EndlessNumTeammates = 6;
		int EndlessNumOpponents = 5;		// one more from level 4, as above

		// Layout (cm, degrees)
		float MinPassDistance = 800.f;		// team-mates stand between these distances from the player
		float MaxPassDistance = 2600.f;
		// Six zones around the player, relative to where he looks: two in front (left and right of straight
		// ahead), two level with him, two behind. Each team-mate gets one (and his marker stands near him).
		// Off: the old even fan (SpreadHalfAngle).
		bool ZoneLayout = true;
		float ZoneFrontAngle = 35.f;		// degrees from straight ahead to the front zones' centres
		float ZoneMiddleAngle = 90.f;		// ... the middle zones' (90: square to either side)
		float ZoneBackAngle = 145.f;		// ... the back zones'
		float ZoneHalfWidth = 15.f;			// degrees either side of a zone's centre a team-mate can be
		float MinBotSpacing = 500.f;		// cm: team-mates at least this far apart (and from the one with the ball)
		float SpreadHalfAngle = 180.f;		// the fan (ZoneLayout off): 180, team-mates all the way round
		float TightMarkDistance = 200.f;
		float LooseMarkDistance = 750.f;

		// Bots (cm/s); speeds are for level 2 and grow by SpeedGainPerLevel per set of passes after it
		float FriendlySpeed = 260.f;
		float EnemySpeed = 300.f;
		float SpeedGainPerLevel = 0.15f;
		float MaxSpeedScale = 2.f;
		float FriendlyReach = 150.f;
		float FriendlyReachStanding = 220.f;
		float EnemyReach = 130.f;
		float HoldTime = 0.7f;
		float CloseDownSpeedScale = 1.8f;
		float ReturnPassSpeedByLevel[5] = { 1.f, 1.5f, 1.5f, 2.f, 2.3f };

		unsigned RandomSeed = 0;			// 0: a new game every time (from the clock); else the same layouts and choices every Play

		// ---- AI (the settings are on the AI Manager object) ----
		/** The scene's AI Manager, or null (then the AI runs on the defaults). */
		AiManagerComponent* FindAiManager() const;
		/** The AI settings in force: the scene's AI Manager's, or the defaults. */
		const AiManagerComponent& GetAi() const;
		/** The profile in force now. */
		const football::AiProfile& GetAiProfile() const;
		/** The world the AI read on its last think (the AI debugger and the tests look at it). */
		const football::World& GetAiWorld() const { return m_AiWorld; }
		/** The AI director (AI Manager > AI director): the record, its decisions, the knobs it turned. */
		football::EndlessDirector& GetDirector() { return m_Director; }
		/** Does it work in this run, on this level (EndlessDirectorSettings)? */
		bool IsDirected() const;

		// ---- Upgrades: every few passes the player picks a card, for the rest of the run (Upgrades.h) ----
		football::UpgradeSettings Upgrades;
		/** What he has picked in this run, and the cards on the table. */
		football::RunUpgrades& GetRunUpgrades() { return m_Upgrades; }
		const football::RunUpgrades& GetRunUpgrades() const { return m_Upgrades; }
		/** Do passes count towards one in this run, on this level (UpgradeSettings)? */
		bool HasUpgrades() const;
		/** Lays out cards now, if there is anything left to pick. The HUD shows them and the game waits. */
		void OfferUpgrades();

		/**
		 * Loaded from a scene saved before the AI Manager existed: the AI settings that were in this Game
		 * Manager (its whole JSON; AiManagerComponent::Load reads the same keys). ScanPassGame moves them
		 * to a new AI Manager when the scene loads, then clears them.
		 */
		const Json* GetLegacyAiSettings() const { return m_LegacyAi.get(); }
		void ClearLegacyAiSettings() { m_LegacyAi.reset(); }
		/** The characters this run (football::FriendType / EnemyType values), for the inspector and tests. */
		uint8_t GetFriendType(int index) const { return index >= 0 && index < (int)m_Friends.size() ? m_Friends[(size_t)index].Type : 0; }
		uint8_t GetEnemyType(int index) const { return index >= 0 && index < (int)m_Enemies.size() ? GetTypeNow((size_t)index) : 0; }
		int GetEnemyMarkedFriend(int index) const { return index >= 0 && index < (int)m_Enemies.size() ? m_Enemies[(size_t)index].MarkedFriend : -1; }
		// ---- Tackles ----
		/** The nearest active opponent starts a tackle (or a fake one) now, if the player has the ball. */
		void RequestTackle(bool fake);
		struct TackleStats
		{
			int Crouches = 0;		// wind-ups started, fakes included
			int Fakes = 0;
			int Won = 0;			// the ball won (a life lost)
			int Dodged = 0;			// reached him while he was invincible (a dash)
			int Missed = 0;			// lunged and did not reach
		};
		const TackleStats& GetTackleStats() const { return m_TackleStats; }
		void ResetTackleStats() { m_TackleStats = {}; }
		// ---- Sneaks (an opponent creeping up behind the player to steal the ball) ----
		/** The nearest active opponent behind the player starts sneaking now, if the player has the ball. */
		void RequestSneak();
		struct SneakStats
		{
			int Started = 0;		// went for it
			int Caught = 0;			// seen on the way (then charged, or froze and backed off)
			int Committed = 0;		// seen, then tackled (at once when close, or at the end of a charge)
			int GaveUp = 0;			// charged but never got close enough
			int Pokes = 0;			// got close and poked at the ball
			int Won = 0;			// stole it (a life lost)
			int Shielded = 0;		// poked while the player was looking: missed (SneakSettings::SeenStealsFail)
			int Dodged = 0;			// reached him while he was invincible (a dash)
			int Missed = 0;			// poked and did not reach
		};
		const SneakStats& GetSneakStats() const { return m_SneakStats; }
		/** The enemy team rules' counts this run: covers, stand-downs, swaps. */
		const football::TeamRulesStats& GetTeamRulesStats() const { return m_TeamRules.Stats; }
		/** This run: runs told to markers (Listening), crossing runs started. */
		int GetListenTells() const { return m_ListenTells; }
		int GetCrossRuns() const { return m_CrossRuns; }
		void ResetSneakStats() { m_SneakStats = {}; }
		// ---- The ENDLESS chaser (AI Manager > Characters > Chaser) ----
		/** In an ENDLESS run with no chaser out: the next one comes now. */
		void RequestChaser() { m_ChaserNextSpawn = -1.0; }
		struct ChaserStats
		{
			int Spawned = 0;
			int Tackles = 0;		// crouched to tackle
			int Won = 0;			// the tackle won the ball (a life lost)
			int Dodged = 0;			// reached him while he was invincible (a dash)
			int Missed = 0;			// lunged and did not reach
			int GaveUp = 0;			// fell too far behind
		};
		const ChaserStats& GetChaserStats() const { return m_ChaserStats; }
		void ResetChaserStats() { m_ChaserStats = {}; }
		/** The chaser's bot while one is out (ENDLESS), else null. */
		const BotComponent* GetChaser() const { return m_Chaser.Active ? GetBot(m_Chaser) : nullptr; }
		// ---- The presser (AI Manager > Characters > Presser) ----
		/** Not in ENDLESS, while the player has the ball: the opponent nearest to him takes him on now. */
		void RequestPresser();
		/** The opponent taking the player on (index among the opponents), -1: none. */
		int GetPresser() const { return m_Presser; }
		/** Who the bots of this run are among real players (AI Manager > Premier League data), for the inspector. */
		struct PlayerNumbers
		{
			std::string Name;
			football::Line InLine;
			float TopSpeed;			// cm/s, 0: he has none of his own
			float ReactionTime;		// s, his character's share included
			bool OwnReactionTime;	// a real player's (else the level's)
		};
		std::vector<PlayerNumbers> GetPlayerNumbers(bool opponents) const;
		struct PressStats
		{
			int Sent = 0;
			int Tackles = 0;		// crouched to tackle (fakes too)
			int Won = 0;			// the tackle won the ball (a life lost)
			int Dodged = 0;			// reached him while he was invincible (a dash)
			int Missed = 0;			// lunged and did not reach
			int Blocked = 0;		// a pass went into his body
		};
		const PressStats& GetPressStats() const { return m_PressStats; }
		void ResetPressStats() { m_PressStats = {}; }
		// ---- The player's fake passes ----
		struct FakeStats
		{
			int Fakes = 0;
			int Fooled = 0;			// opponents who went for one (each of them counts)
		};
		const FakeStats& GetFakeStats() const { return m_FakeStats; }
		void ResetFakeStats() { m_FakeStats = {}; }

		/** Milliseconds the bots spent thinking last frame (all of them, added up). */
		float GetThinkMilliseconds() const { return m_ThinkMilliseconds; }

		// Player (copied to the spawned PlayerComponent)
		float ScanAngle = 80.f;				// degrees (UScanLookComponent)
		float ScanSpeed = 14.f;				// interpolation speed
		float EyeHeight = 165.f;			// cm
		float HoldDistance = 60.f;			// cm from the player's centre to the ball's: capsule radius + ball radius + 15
		// His dash (Space, with the ball at his feet); a change counts at once, also while playing
		float DashSpeed = 1200.f;			// cm/s (he walks at PlayerComponent::MaxWalkSpeed, 600)
		float DashTime = 1.f;				// seconds at that speed (0: he cannot dash)
		float DashInvulnerableTime = 0.2f;	// seconds at the start of it no tackle can win the ball (0: off)
		// The player's body, only to be seen (a figure as the team-mates', from their template, in his own kit)
		bool PlayerBody = true;
		DirectX::XMFLOAT3 PlayerKitColor = { 0.012f, 0.012f, 0.015f };	// black
		float PlayerBodyBack = 15.f;		// cm behind the eyes in first person, so the feet show looking down

		// ENDLESS (the dead zone's own speed and start distance are on the Dead Zone object)
		float EndlessSpreadHalfAngle = 70.f;	// team-mates within this many degrees of the run direction
		bool EndlessZoneLayout = false;			// ENDLESS uses the six zones too (round the run direction) instead
		float EndlessMinZoneGap = 800.f;		// cm; nobody is placed closer than this to the zone
		// The stands go with the run: copies of the scene's stands, end to end along both sides, moved
		// from behind the player to ahead of him as he goes. The run then goes along the stands (the
		// way along them nearer to where the player faces), and the grass is only grown between them.
		bool EndlessStands = true;
		float StandsAhead = 120000.f;			// cm of stand kept ahead of the player: far enough that the copy
												// moved up from behind appears where the stand is a few pixels tall
		float StandsBehind = 8000.f;			// cm of stand kept behind him

		// ---- Player model (engine addition): a glTF file the bots wear instead of the code-built
		// figure, bent by the same poses (game/PlayerModel, FigureSkin). Empty: the figure. ----
		std::string PlayerModel;							// path from the project folder (assets/models/...)
		std::string HairModel;								// optional: a hair file made for that model
		float PlayerModelHeight = 0.f;						// cm, feet to the top of the head; 0: as modelled
		float PlayerModelTurn = 0.f;						// degrees about up, for a model that does not face glTF's front
		DirectX::XMFLOAT3 HairColor = { 0.05f, 0.035f, 0.025f };

	private:
		/** AFootballDrillManager::FBotSlot */
		struct BotSlot
		{
			GameObject::Id Id = GameObject::kInvalidId;
			DirectX::XMFLOAT2 Home = { 0.f, 0.f };	// its place in the layout
			int MarkedFriend = -1;			// opponents: index of the team-mate they mark
			float MarkDistance = 0.f;
			float MarkSide = 0.f;			// sideways offset from the passing lane
			bool Active = true;
			uint8_t Type = 0;				// football::FriendType or EnemyType, for the run
			// Who he is among real players, for the run (football::LeagueSettings): the line he plays in, how good he is
			// (0..1), and which of the two numbers he has when it is one per bot
			football::Line InLine = football::Line::Midfield;
			float SpeedRank = 0.5f;
			float ReactionRank = 0.5f;
			bool HasSpeed = false;			// his top speed (else his reaction time)
			int TacklePhase = 0;			// last frame's (football::TacklePhase), to see it change
			bool TackleResolved = false;	// this lunge (or poke) has already won the ball or been dodged
			int SneakPhase = 0;				// last frame's (football::SneakPhase), to see it change
			int Footfall = 0;				// which half of the run cycle its feet were in: a change is a step
			bool MarksPassBack = false;		// opponents: marks the team-mate with the ball (stands aside)
			int CoverFriend = -1;			// opponents: orders from the enemy team rules (TeamRules)
			DirectX::XMFLOAT2 CoverSpot = { 0.f, 0.f };
			int CoverOther = -1;			// ... marking two: the other one, and how many opponents are near the pass to each
			int CoverCrowd = 0;
			int CoverOtherCrowd = 0;
			bool Fooled = false;			// opponents: going for a fake pass (to count them)
			bool Hold = false;				// opponents: switched on a crossing run, holding at HoldSpot
			DirectX::XMFLOAT2 HoldSpot = { 0.f, 0.f };
			bool StandDown = false;
			// Opponents: the last run they heard (Listening)
			int HeardFriend = -1;
			double HeardTime = -1.0e9;
			DirectX::XMFLOAT2 HeardPosition = { 0.f, 0.f };
			DirectX::XMFLOAT2 HeardVelocity = { 0.f, 0.f };
			// Team-mates: their runs as their markers will hear them (Listening) ...
			bool ListenRunning = false;
			DirectX::XMFLOAT2 ListenDirection = { 0.f, 0.f };
			double ListenTellAt = -1.0;		// m_Time to tell the marker (< 0: nothing to tell)
			double ListenToldAt = -1.0e9;	// m_Time he was last told
			// ... and a crossing run with another team-mate (CrossSettings)
			int CrossWith = -1;
			DirectX::XMFLOAT2 CrossDirection = { 0.f, 0.f };
			double CrossStart = 0.0;
			double CrossReadyAt = 0.0;		// m_Time from when he may cross again
		};

		void SpawnBots(Scene& scene, GameObject::Id templateId, int count, const char* namePrefix, std::vector<BotSlot>& outSlots);
		/** Directions (degrees from the base yaw) for the team-mates' places: zones or fan, one each, shuffled. */
		std::vector<float> MakeLayoutAngles(int count, bool zones, float spreadHalfAngle, float& jitterOut);
		/** A character for every bot, for the run (BotTypes). */
		void RollBotTypes();
		/** Which player every bot is, for the run (LeagueSettings). */
		void RollPlayers();
		/** Has he a real player's top speed (else: reaction time) on this level (LeagueSettings)? */
		bool HasLeagueNumber(const BotSlot& slot, bool speed) const;
		/** ... a reaction time of his own? Never the presser: his is set by hand. */
		bool HasOwnReactionTime(const BotSlot& slot, bool opponent, int type) const;
		/** His own top speed (cm/s), 0: none, he goes by the Game Manager's speeds. */
		float GetTopSpeed(const BotSlot& slot) const;
		/** How late he sees things (s): his own, or the level's (a team-mate 0.15 s), and his character's share of it. */
		float GetReactionTime(const BotSlot& slot, bool opponent, int type) const;
		void SpawnPlayer(Scene& scene);
		/** His dash (the settings above) and what he has got better at in this run. */
		void ApplyPlayerSettings(PlayerComponent& player) const;
		/** The curved pass: how the kick he is aiming now would bend (PlayerComponent::PassBend). */
		void AimCurvedPass(PlayerComponent& player, float deltaSeconds) const;
		BallComponent::Bend FindPassBend(const PlayerComponent& player, const BallComponent& ball, float most) const;
		void SetBotActive(BotSlot& slot, bool active);
		void PutBotsAway();
		void LayoutBots(int keepFriend, int keepEnemy);
		/** This run has the player in a place of the formation (never ENDLESS). */
		bool UsesFormation() const { return UseFormation && !m_Endless; }
		/** Where the player belongs on the pitch: his place in the formation, or the centre spot. */
		DirectX::XMFLOAT2 GetPlayerSpot() const;
		/** Not in ENDLESS: moves the player, the ball and the kept bot together, the player to the centre spot. */
		void RecentrePlay(int keepFriend, int keepEnemy);
		void UpdateState(float deltaSeconds);
		/** The bots think (FootballAi) and are handed their decisions (AFootballDrillManager::UpdateBots, now AI). */
		void UpdateBots(float deltaSeconds);
		/** A bot with an order from the AI debugger: his legs do that instead (ai::DebugOrder). */
		void ObeyOrder(BotComponent& bot) const;
		/** This frame's snapshot for the AI, and the senses' history. */
		void BuildAiWorld();
		/** The enemy team rules (TeamRules): orders for the opponents before they think, swapped marks. */
		void UpdateEnemyTeamRules();
		/** Listening: a team-mate's change of run, told to his marker a moment later (ListenSettings). */
		void UpdateListening();
		/** Crossing runs: two team-mates close together may swap places through each other (CrossSettings). */
		void UpdateCrossRuns();
		// AI director: one round's record. Opened when the ball comes to the player, his view followed
		// every frame he holds it, the kick noted, closed with the outcome.
		void OpenRound();
		void TrackRound(float deltaSeconds);
		void RecordKick(float powerScale);
		void CloseRound(DrillMessage outcome);
		bool AreTeamRulesOn() const;
		/** Every bot forgets what it knew and gets its tree again (a new layout: they have to look again). */
		void ResetAgents();
		/** Hands every bot the tree now in use when one changed (the behaviour tree editor's Apply). */
		void RefreshAgentTrees();
		/** Has that opponent seen this pass (the ball moving, just now)? Only then can it cut it out. */
		bool IsAwareOfBall(const BotSlot& enemy) const;
		void UpdateHudState(float deltaSeconds);
		/** ENDLESS: moves the zone and everybody's places forward, ends the run in the zone. */
		void UpdateEndless(float deltaSeconds);
		void BeginEndlessRun();

		// ENDLESS stands (see EndlessStands)
		/** One stand of the scene and its copies for ENDLESS. */
		struct StandRow
		{
			GameObject::Id Original = GameObject::kInvalidId;
			float Side = 0.f;		// its front line, along m_StandSide
			float Along = 0.f;		// its centre, along m_StandAxis: the copies repeat from here
			float Yaw = 0.f;
			std::vector<GameObject::Id> Copies;
		};
		/** Finds the stands and makes their copies (hidden), once per play. */
		void BuildStandRows();
		/** ENDLESS: the copies instead of the stands; otherwise the stands. */
		void ShowEndlessStands(bool endless);
		/**
		 * Moves the copies so they cover StandsBehind .. StandsAhead around the player.
		 */
		void UpdateEndlessStands();
		/** Pulls a point on the ground inside the corridor, margin cm from the stands' fronts. */
		void ClampIntoCorridor(DirectX::XMFLOAT2& point, float margin) const;
		/** The ball bounces off the stands' front barriers instead of rolling into them. */
		void KeepBallInCorridor();
		/** The speed and aim point of a return pass from the ball to the player (led in ENDLESS). */
		float GetReturnPassSpeed(float distance) const;

		// The ball
		BallComponent* GetBall() const;
		DirectX::XMFLOAT3 GetBallLocation() const;
		DirectX::XMFLOAT3 GetBallVelocity() const;
		void StopBall();
		DirectX::XMFLOAT3 GetHoldLocation() const;
		void PutBallAtPlayersFeet();
		void HoldBall(float deltaSeconds);
		void GiveBallToPlayer(bool bringBall);
		/** Where the ball's path passes closest to a point, as far as the ball will still roll. */
		DirectX::XMFLOAT2 GetPointOnBallPath(const DirectX::XMFLOAT2& location) const;

		void BeginPass();
		void LoseLife(DrillMessage reason);
		void ShowResult(DrillMessage message, const DirectX::XMFLOAT3& color, int livesLeftToShow = -1);
		void SetState(State state);

		/** Lives at the start of this run. */
		int GetStartLives() const { return std::max(m_FreePlay ? FreePlayLives : NumLives, 1); }
		int GetTier() const { return m_PassesPlayed / (BallsPerLevel > 0 ? BallsPerLevel : 1); }
		bool IsMovingLevel() const { return GetLevel() >= 1; }
		bool IsEveryoneMarkedLevel() const { return GetLevel() >= 3; }
		float GetSpeedScale() const;
		float GetReturnPassScale() const;

		DirectX::XMFLOAT2 GetPlayerGround() const;
		DirectX::XMFLOAT2 GetGroundOf(const BotSlot& slot) const;
		BotComponent* GetBot(const BotSlot& slot) const;
		Scene* GetSceneOfOwner() const;

		float RandomRange(float low, float high);
		int RandomInt(int low, int high);	// inclusive

		// Play-mode state (meaningless in edit mode; not saved).
		std::vector<BotSlot> m_Friends;
		std::vector<BotSlot> m_Enemies;
		int m_RunFriends = 0;				// the first of m_Friends this many play this run (ENDLESS has its own number)
		GameObject::Id m_Player = GameObject::kInvalidId;
		State m_State = State::NotStarted;
		float m_StateTime = 0.f;
		float m_Time = 0.f;
		float m_DecisionTimeLeft = 0.f;
		float m_DecisionTimeTotal = 0.f;
		int m_PassesPlayed = 0;
		int m_PassesCompleted = 0;
		TackleStats m_TackleStats;
		int m_ForceTackleEnemy = -1;
		bool m_ForceFake = false;
		SneakStats m_SneakStats;
		football::TeamRulesState m_TeamRules;
		// Listening and crossing runs: their own random numbers (the layouts' sequence stays as it was).
		std::mt19937 m_TeamPlayRandom;
		double m_CrossNextCheck = 0.0;
		int m_ListenTells = 0;
		int m_CrossRuns = 0;
		// Upgrades
		football::RunUpgrades m_Upgrades;
		std::mt19937 m_UpgradeRandom;
		bool m_UpgradeDue = false;						// a choice is due: a moment after the pass arrived
		// AI director
		football::EndlessDirector m_Director;
		football::RoundRecord m_Round;
		bool m_RoundOpen = false;
		float m_RoundStart = 0.f;
		DirectX::XMFLOAT2 m_RoundForward = { 1.f, 0.f };	// "behind" is measured from this (RoundRecord)
		uint64_t m_RoundViewBins = 0;					// 10-degree sectors of the circle his view has been in
		std::vector<DirectX::XMFLOAT2> m_RoundViews;	// (seconds, view radians) a frame, while he holds the ball
		// The ENDLESS chaser: one bot, made at the start of play and shown while one is out. In the AI's
		// snapshot it is the opponent after the last layout one (index m_Enemies.size()).
		BotSlot m_Chaser;
		double m_ChaserNextSpawn = 0.0;	// m_Time when the next one comes (< 0: now)
		bool m_ChaserTackled = false;	// this one has started its tackle (it goes when that is over)
		ChaserStats m_ChaserStats;
		/** Spawns, retires and respawns the chaser (ENDLESS). */
		void UpdateChaser();
		// The presser: one of m_Enemies, from the pass back to the next layout, with a tree of his own.
		int m_Presser = -1;
		std::vector<int> m_PressMen;	// the team-mates marked when he set off (his own among them)
		int m_PressLeft = -1;			// his own: the one he left, free until somebody else has him
		PressStats m_PressStats;
		/**
		 * An opponent leaves his man to take the player on: the marker of the team-mate who passed back
		 * (passer), if he is within PresserSettings::MarkerWithin of the player, else the nearest to the player.
		 */
		void StartPress(int passer);
		/** Is an opponent (but the presser) in the way of a pass from the player to this team-mate? */
		bool IsPassCovered(int friendIndex) const;
		/** An opponent's character as the AI has it now: the presser's while he is one. */
		uint8_t GetTypeNow(size_t enemy) const { return (int)enemy == m_Presser ? (uint8_t)football::EnemyType::Presser : m_Enemies[enemy].Type; }
		// The player's fake passes
		football::FakePass m_Fake;
		FakeStats m_FakeStats;

		// ---- Bots are solid to each other ----
		/**
		 * Pushes overlapping bots apart (circles: GetBlockRadius, so a shielding F1's arms count). A
		 * team-mate shielding stands his ground against an opponent: the opponent takes all of the push.
		 */
		void SeparateBots();
		/**
		 * Where a bot should head for its move target this frame: straight there, or, if another bot is
		 * in the way, round him (the tangent point on the side the path already leans to, kept while
		 * the same bot is in the way so it does not dither). Not round one standing at the target.
		 */
		DirectX::XMFLOAT2 SteerAround(const BotComponent& bot, const DirectX::XMFLOAT2& target);
		std::unordered_map<GameObject::Id, std::pair<GameObject::Id, int>> m_Detours;	// bot -> (bot in the way, side)
		/** Puts the chaser away; the next comes after RespawnDelayMin..Max. */
		void RetireChaser();
		int m_ForceSneakEnemy = -1;
		int m_SneakingEnemy = -1;			// last frame's sneak (one at a time), for the AI's snapshot
		uint32_t m_TreeVersion = 0;			// ai::TreeLibrary version the bots' trees come from
		/** Hit checks and sounds for the opponents' tackles and sneaks' pokes (while the player has the ball). */
		void UpdateTackles();
		/** A sneak or a tackle won the ball: a life, and the opponent has it (the chaser: he gets it back at his feet). */
		void WinBallForEnemy(int enemy, DrillMessage reason, float shake);
		/** Who is sneaking, the sneaks' counts, and the footsteps you hear. */
		void UpdateSneaks();
		int m_LivesLeft = 3;
		int m_HolderFriend = -1;
		int m_HolderEnemy = -1;
		int m_LastPasserFriend = -1;
		bool m_HolderKickStarted = false;	// the bot with the ball has started his kick animation
		bool m_Endless = false;
		bool m_FreePlay = false;			// this run is FREE PLAY
		std::vector<StandRow> m_StandRows;
		bool m_StandsBuilt = false;
		bool m_EndlessStandsShown = false;
		DirectX::XMFLOAT2 m_StandAxis = { 1.f, 0.f };	// along the stands
		DirectX::XMFLOAT2 m_StandSide = { 0.f, 1.f };	// across them
		bool m_HasCorridor = false;
		float m_CorridorCentre = 0.f;					// along m_StandSide
		float m_CorridorHalfWidth = 0.f;
		DirectX::XMFLOAT2 m_RunOrigin = { 0.f, 0.f };
		DirectX::XMFLOAT2 m_RunDirection = { 1.f, 0.f };
		float m_RunBest = 0.f;				// furthest progress along the run direction, cm
		int m_RunNumber = 0;
		DrillHudState m_Hud;
		std::mt19937 m_Random;

		// AI
		std::shared_ptr<const Json> m_LegacyAi;	// see GetLegacyAiSettings
		football::World m_AiWorld;
		ai::StimulusHistory m_Senses;
		float m_ThinkMilliseconds = 0.f;
	};
}
