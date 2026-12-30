#pragma once

#include "game/LlmDirector.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ge
{
	class AiManagerComponent;
	class GameManagerComponent;
}

namespace ge::football
{
	/**
	 * AI director (AI Manager > AI director): every LevelsPerBatch rounds (the player gets the ball, one
	 * decision, its outcome: a level of ENDLESS, a pass of a level elsewhere) it reads how the player played
	 * them and makes the opponents a little harder where he is weakest. Only ever harder; a batch moves at
	 * most MaxChanges knobs by at most MaxStepsPerChange steps each, never past a knob's limit. In ENDLESS
	 * from the start; in START GAME and FREE PLAY from FromLevel on.
	 *
	 * Who decides: a local language model (UseLlm, a GGUF file at ModelPath, run by llama.cpp on
	 * Threads CPU threads in the background), told what the knobs do and when each fits; or, with
	 * no model, the model failing or slower than TimeoutSeconds, the built-in rules (the same
	 * table). Until the answer is in, nothing changes; it is applied when the next round starts,
	 * and the record is cleared then (the next batch is recorded from there).
	 *
	 * The changes are for this run only: a new run, or leaving it, puts every knob back.
	 */
	struct EndlessDirectorSettings
	{
		bool Enabled = true;
		bool InStartGame = true;
		bool InFreePlay = true;
		int FromLevel = 5;				// START GAME and FREE PLAY: 1 .. 5
		int LevelsPerBatch = 10;		// rounds
		int MaxChanges = 3;				// knobs per batch
		int MaxStepsPerChange = 2;		// steps per knob per batch (a knob's step: kKnobs)
		bool UseLlm = true;
		std::string ModelPath = "models/qwen2.5-1.5b-instruct-q4_k_m.gguf";	// from the working folder (the project's)
		int Threads = 2;
		float TimeoutSeconds = 30.f;	// real time
		int MaxTokens = 200;
	};

	/**
	 * One round, as the player played it. Behind, left and right are measured from the way the run goes; outside
	 * ENDLESS from the way he faced when the ball came (behind) and the way his team attacks (left, right, back).
	 */
	struct RoundRecord
	{
		uint8_t Outcome = 0;			// the DrillMessage it ended with
		bool Kicked = false;
		float DecisionTime = 0.f;		// s: ball at his feet to the kick (to the end without a kick)
		float DecisionAllowed = 0.f;	// s on the clock
		float Power = 0.f;				// 0..1: how much of a full charge the kick had
		bool HasReceiver = false;		// the kick went towards a team-mate (within 25 degrees)
		float PassDistance = 0.f;		// cm to him
		float ScanCoverage = 0.f;		// 0..1 of the full circle his view swept while he had the ball
		bool LookedBehind = false;		// his view went more than 120 degrees off forward
		float LookAtReceiver = 0.f;		// 0..1 of the decision his view was within 15 degrees of the receiver
		bool ReceiverMarkerAway = false;	// the receiver's marker was not looking at him at the kick
		bool ReceiverCrossing = false;	// the receiver was on a crossing run
		int Side = 0;					// -1 left, 1 right (0: straight)
		bool Backward = false;			// played back
	};

	/** The batch in numbers (rates 0..1 of rounds, or of passes to a team-mate). */
	struct PlayerSummary
	{
		int Rounds = 0;
		int Passes = 0;					// kicks towards a team-mate
		float Completed = 0.f;
		float Intercepted = 0.f;		// intercepted, or nobody got it
		float Robbed = 0.f;				// tackled, stolen
		float TooSlow = 0.f;			// the clock ran out, or the dead zone caught him
		float DecisionMean = 0.f;		// s
		float DecisionShare = 0.f;		// of the time on the clock
		float PowerMean = 0.f;
		float LowPower = 0.f;			// kicks under 30% charge
		float CoverageMean = 0.f;
		float LookedBehind = 0.f;
		float LookAtReceiver = 0.f;
		float ToFreeMan = 0.f;			// passes to a man his marker was not looking at
		float ToCrossing = 0.f;
		float Left = 0.f;
		float Right = 0.f;
		float Backward = 0.f;
		float Short = 0.f;				// passes under 10 m
		float Long = 0.f;				// over 20 m
		float DistanceMean = 0.f;		// cm

		float Failed() const { return Intercepted + Robbed + TooSlow; }
	};

	PlayerSummary Summarize(const std::vector<RoundRecord>& rounds);
	/** The summary in plain English, a line a figure (shown in the inspector and given to the model). */
	std::string Describe(const PlayerSummary& summary);

	/** The knobs the director may turn, and how. */
	struct KnobInfo
	{
		const char* Id;					// as the model names it
		const char* Label;				// as the inspector shows it
		const char* Effect;				// what turning it does (the model is told)
		const char* UseWhen;			// which habit it answers (the model is told; the rules use the same)
		float Step;						// one step, the harder way
		float Limit;					// never past this
		bool Lower;						// harder is lower (a shorter time, a closer distance)
	};
	int GetKnobCount();
	const KnobInfo& GetKnob(int knob);
	int FindKnob(const std::string& id);

	/** A batch's decision: which knobs, how many steps, and why. */
	struct DirectorChange
	{
		int Knob = -1;
		int Steps = 0;
	};
	struct DirectorDecision
	{
		std::vector<DirectorChange> Changes;
		std::string Reason;
		std::string Source;				// "AI", "rules", "rules (AI: ...)"
	};

	/** What has been changed in this run, for the inspector. */
	struct DirectorHistoryEntry
	{
		int Batch = 0;
		std::string Knob;
		float From = 0.f;
		float To = 0.f;
		int Steps = 0;
		std::string Reason;
		std::string Source;
	};

	class EndlessDirector
	{
	public:
		enum class Phase
		{
			Recording,		// filling the batch
			Waiting,		// the model is thinking (nothing changes meanwhile)
			Staged			// decided: applied when the next round starts
		};

		/** A new run (or leaving one): every knob back to its value before this run, the record cleared. */
		void Reset(AiManagerComponent* ai, GameManagerComponent& game);

		/** A round is over: recorded; at a full batch (and none waiting) the decision is asked for. */
		void AddRound(const RoundRecord& round, AiManagerComponent& ai, GameManagerComponent& game);

		/** Every frame: collects the model's answer (or gives up on it after TimeoutSeconds). */
		void Update(AiManagerComponent& ai, GameManagerComponent& game);

		/** A round starts: a staged decision is applied now, and the record cleared. */
		void OnLevelStart(AiManagerComponent& ai, GameManagerComponent& game);

		/** Asks now with what is recorded (the inspector's button; at least one round). */
		void DecideNow(AiManagerComponent& ai, GameManagerComponent& game);

		// The inspector
		Phase GetPhase() const { return m_Phase; }
		int GetLevelsRecorded() const { return (int)m_Rounds.size(); }
		int GetBatches() const { return m_Batch; }
		const std::string& GetLastSummary() const { return m_LastSummary; }
		const std::string& GetLastAnswer() const { return m_LastAnswer; }
		const DirectorDecision& GetLastDecision() const { return m_Last; }
		const std::vector<DirectorHistoryEntry>& GetHistory() const { return m_History; }
		int GetStepsTaken(int knob) const { return knob >= 0 && knob < (int)m_StepsTaken.size() ? m_StepsTaken[(size_t)knob] : 0; }
		bool IsModelAvailable() const { return LlmDirector::IsCompiledIn(); }
		/** Its value now (the first it sets, for knobs on every level: the hardest level's). */
		static float GetKnobValue(int knob, AiManagerComponent& ai, GameManagerComponent& game);
		/** Can it still go harder (not at its limit, and in use)? */
		static bool CanTurn(int knob, AiManagerComponent& ai, GameManagerComponent& game);

		/** The built-in rules (also the fallback): pure, so they can be tested. */
		static DirectorDecision DecideByRules(const PlayerSummary& summary, const EndlessDirectorSettings& settings, const std::vector<bool>& canTurn);
		/** Checks and caps a model's answer (JSON): unknown or used-up knobs and extra steps are dropped. */
		static bool ParseAnswer(const std::string& text, const EndlessDirectorSettings& settings, const std::vector<bool>& canTurn, DirectorDecision& out, std::string& error);
		/** How much a batch may change, by how badly it went: none from 50% failed, one step of one knob from 30%. */
		static void CapByFailure(const PlayerSummary& summary, DirectorDecision& decision);

	private:
		void Decide(AiManagerComponent& ai, GameManagerComponent& game);
		void Stage(DirectorDecision decision);
		void Apply(AiManagerComponent& ai, GameManagerComponent& game);
		std::vector<bool> GetCanTurn(AiManagerComponent& ai, GameManagerComponent& game) const;
		std::string MakeSystemPrompt(const EndlessDirectorSettings& settings, AiManagerComponent& ai, GameManagerComponent& game, const std::vector<bool>& canTurn) const;
		static std::string MakeGrammar(const EndlessDirectorSettings& settings, const std::vector<bool>& canTurn);

		std::vector<RoundRecord> m_Rounds;
		Phase m_Phase = Phase::Recording;
		PlayerSummary m_Summary;			// of the batch being decided
		DirectorDecision m_Staged;
		DirectorDecision m_Last;
		std::string m_LastSummary;
		std::string m_LastAnswer;
		int m_Batch = 0;
		std::vector<int> m_StepsTaken;
		std::vector<DirectorHistoryEntry> m_History;
		// The knobs' values before this run (per knob, every value it sets), taken at the first change.
		std::vector<std::vector<float>> m_Base;
		bool m_HasBase = false;
		// The model's thread: each copy of the director (components are copied: play mode, duplicating)
		// gets one of its own, idle; a copy made while one was waiting falls back to the rules.
		struct LlmHandle
		{
			std::unique_ptr<LlmDirector> Model = std::make_unique<LlmDirector>();
			LlmHandle() = default;
			LlmHandle(const LlmHandle&) : Model(std::make_unique<LlmDirector>()) {}
			LlmHandle& operator=(const LlmHandle&) { return *this; }
			LlmHandle(LlmHandle&&) noexcept = default;
			LlmHandle& operator=(LlmHandle&&) noexcept = default;
		};
		LlmHandle m_Llm;
		double m_AskedAt = 0.0;				// real time, s
	};
}
