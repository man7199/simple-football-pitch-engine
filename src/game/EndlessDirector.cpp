#include "game/EndlessDirector.h"

#include "core/Json.h"
#include "core/Log.h"
#include "game/AiManager.h"
#include "game/GameManager.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <utility>

namespace ge::football
{
	namespace
	{
		enum Knob : int
		{
			kSneakRange,
			kSneakSpeed,
			kSneakCooldown,
			kEnemySpeed,
			kCatchUp,
			kTightMark,
			kCloseDown,
			kTackle,
			kInterceptRange,
			kReaction,
			kPredict,
			kHeadTurn,
			kReadEyes,
			kShoulderCheck,
			kGlanceLonger,
			kListenDelay,
			kSwitchWithin,
			kGapLean,
			kLaneBlocker,
			kVisionRange,
			kKnobCount
		};

		// id, label, effect, use when, step (the harder way), limit, harder is lower
		const KnobInfo kKnobs[kKnobCount] = {
			{ "sneak_range", "Sneak: range (cm)", "opponents start creeping up behind the player to steal from further away", "he rarely looks around or behind him", 100.f, 2000.f, false },
			{ "sneak_speed", "Sneak: speed", "opponents creep up faster", "he rarely looks around or behind him", 0.05f, 1.6f, false },
			{ "sneak_cooldown", "Sneak: cooldown (s)", "opponents try creeping up again sooner", "he rarely looks around, or takes long over his decisions", 0.5f, 1.5f, true },
			{ "enemy_speed", "Opponents' speed (cm/s)", "every opponent runs faster", "his passes are weak (low kick power), or he wins too easily", 10.f, 420.f, false },
			{ "catch_up", "Catch-up sprint", "a marker left behind sprints harder to get back", "his passes are weak, so markers have time to recover", 0.05f, 0.6f, false },
			{ "tight_mark", "Tight mark distance (cm)", "markers stand closer to their men", "his passes are weak or short", 10.f, 120.f, true },
			{ "close_down", "Close-down speed", "the marker of a man who just passed rushes the player faster", "he takes long over his decisions", 0.05f, 2.4f, false },
			{ "tackle", "Tackle chance", "opponents near the player go for a tackle more often", "he takes long over his decisions", 0.05f, 0.95f, false },
			{ "intercept_range", "Intercept range (cm)", "opponents leave their man further to cut out a pass", "he plays many long passes", 50.f, 1200.f, false },
			{ "reaction", "Reaction time (s)", "opponents see and react sooner", "he decides very quickly", 0.02f, 0.12f, true },
			{ "predict", "Predicts his man (s)", "markers guess further ahead where their man is running", "he decides very quickly, or passes into runs", 0.05f, 0.6f, false },
			{ "head_turn", "Head turn speed (deg/s)", "opponents turn their heads faster (glances are shorter)", "he decides very quickly", 40.f, 900.f, false },
			{ "read_eyes", "Read the eyes", "opponents step further into the lane the player is looking down", "he looks at the man he will pass to for long before the pass", 0.05f, 0.9f, false },
			{ "shoulder_check", "Shoulder check every (s)", "markers glance at their man more often", "he often passes to a man whose marker has just looked away", 0.1f, 0.3f, true },
			{ "glance_longer", "Glance lasts (s)", "markers look at their man for longer each time", "he often passes to a man whose marker has just looked away", 0.03f, 1.2f, false },
			{ "listen_delay", "Listening: told after (s)", "markers hear their man's runs sooner", "he often passes to a man whose marker has just looked away", 0.05f, 0.1f, true },
			{ "switch_within", "Switch on cross: within (cm)", "markers switch men earlier on crossing runs", "he often passes to men on crossing runs", 50.f, 1000.f, false },
			{ "gap_lean", "Cover the gaps: lean (cm)", "while one opponent attacks, the others lean further towards the side passes go", "he passes much more to one side", 25.f, 400.f, false },
			{ "lane_blocker", "E2 blocks from his man (cm)", "lane blockers stand closer to their men", "he plays many short passes", 10.f, 100.f, true },
			{ "vision_range", "Vision range (cm)", "every opponent sees further", "he plays many long passes", 250.f, 8000.f, false },
		};

		/**
		 * Every value a knob sets. Knobs on the levels' settings set all five (a run goes through the
		 * levels as it speeds up), the hardest first (shown as its value). Empty: not in use now (its
		 * feature is off).
		 */
		std::vector<float*> GetTargets(int knob, AiManagerComponent& ai, GameManagerComponent& game)
		{
			std::vector<float*> out;
			auto levels = [&](float AiProfile::* field)
			{
				for (int level = 4; level >= 0; --level)
				{
					out.push_back(&(ai.Levels[level].*field));
				}
			};
			switch (knob)
			{
			case kSneakRange: if (ai.Sneak.Enabled) out.push_back(&ai.Sneak.Range); break;
			case kSneakSpeed: if (ai.Sneak.Enabled) out.push_back(&ai.Sneak.SpeedScale); break;
			case kSneakCooldown: if (ai.Sneak.Enabled) out.push_back(&ai.Sneak.Cooldown); break;
			case kEnemySpeed: out.push_back(&game.EnemySpeed); break;
			case kCatchUp: levels(&AiProfile::CatchUpSprint); break;
			case kTightMark: out.push_back(&game.TightMarkDistance); break;
			case kCloseDown: out.push_back(&game.CloseDownSpeedScale); break;
			case kTackle: if (ai.Tackles.Enabled) out.push_back(&ai.Tackles.Chance); break;
			case kInterceptRange: levels(&AiProfile::InterceptRange); break;
			case kReaction: if (!ai.League.ReplacesReactionTime()) levels(&AiProfile::ReactionTime); break;	// (else every bot has his own)
			case kPredict: levels(&AiProfile::PredictManFor); break;
			case kHeadTurn: levels(&AiProfile::HeadTurnRate); break;
			case kReadEyes: levels(&AiProfile::ReadTheEyes); break;
			case kShoulderCheck: levels(&AiProfile::ShoulderCheckInterval); break;
			case kGlanceLonger: levels(&AiProfile::GlanceMax); levels(&AiProfile::GlanceMin); break;	// the longest first: it stays the longer
			case kListenDelay: if (ai.Listen.Enabled) out.push_back(&ai.Listen.Delay); break;
			case kSwitchWithin: if (ai.TeamRules.SwitchOnCross) out.push_back(&ai.TeamRules.SwitchWithin); break;
			case kGapLean: if (ai.TeamRules.CoverFreeMan) out.push_back(&ai.TeamRules.GapLean); break;
			case kLaneBlocker: if (ai.LaneBlockerDistance > 0.f) out.push_back(&ai.LaneBlockerDistance); break;
			case kVisionRange: levels(&AiProfile::VisionRange); break;
			default: break;
			}
			return out;
		}

		bool AtLimit(const KnobInfo& info, float value)
		{
			return info.Lower ? value <= info.Limit + 1e-4f : value >= info.Limit - 1e-4f;
		}

		float Turned(const KnobInfo& info, float value, int steps)
		{
			if (AtLimit(info, value))
			{
				return value;	// already that hard (or harder, set by hand): left alone
			}
			const float moved = info.Lower ? value - info.Step * (float)steps : value + info.Step * (float)steps;
			return info.Lower ? std::max(moved, info.Limit) : std::min(moved, info.Limit);
		}

		double RealSeconds()
		{
			return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		std::string Percent(float share)
		{
			char text[16];
			std::snprintf(text, sizeof(text), "%.0f%%", share * 100.f);
			return text;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Knobs
	// ---------------------------------------------------------------------------------------------

	int GetKnobCount()
	{
		return kKnobCount;
	}

	const KnobInfo& GetKnob(int knob)
	{
		return kKnobs[std::clamp(knob, 0, kKnobCount - 1)];
	}

	int FindKnob(const std::string& id)
	{
		for (int knob = 0; knob < kKnobCount; ++knob)
		{
			if (id == kKnobs[knob].Id)
			{
				return knob;
			}
		}
		return -1;
	}

	float EndlessDirector::GetKnobValue(int knob, AiManagerComponent& ai, GameManagerComponent& game)
	{
		const std::vector<float*> targets = GetTargets(knob, ai, game);
		return targets.empty() ? 0.f : *targets.front();
	}

	bool EndlessDirector::CanTurn(int knob, AiManagerComponent& ai, GameManagerComponent& game)
	{
		const KnobInfo& info = GetKnob(knob);
		for (const float* value : GetTargets(knob, ai, game))
		{
			if (!AtLimit(info, *value))
			{
				return true;
			}
		}
		return false;
	}

	// ---------------------------------------------------------------------------------------------
	// The record
	// ---------------------------------------------------------------------------------------------

	PlayerSummary Summarize(const std::vector<RoundRecord>& rounds)
	{
		PlayerSummary s;
		s.Rounds = (int)rounds.size();
		if (rounds.empty())
		{
			return s;
		}
		int kicks = 0;
		float decisionShare = 0.f;
		for (const RoundRecord& round : rounds)
		{
			switch ((DrillMessage)round.Outcome)
			{
			case DrillMessage::PassCompleted: s.Completed += 1.f; break;
			case DrillMessage::Intercepted:
			case DrillMessage::NobodyGotIt: s.Intercepted += 1.f; break;
			case DrillMessage::Tackled:
			case DrillMessage::TackledFromBehind:
			case DrillMessage::Stolen: s.Robbed += 1.f; break;
			case DrillMessage::TooSlow:
			case DrillMessage::CaughtByZone: s.TooSlow += 1.f; break;
			default: break;
			}
			s.DecisionMean += round.DecisionTime;
			decisionShare += round.DecisionAllowed > 0.f ? std::min(round.DecisionTime / round.DecisionAllowed, 1.f) : 0.f;
			s.CoverageMean += round.ScanCoverage;
			s.LookedBehind += round.LookedBehind ? 1.f : 0.f;
			if (round.Kicked)
			{
				++kicks;
				s.PowerMean += round.Power;
				s.LowPower += round.Power < 0.3f ? 1.f : 0.f;
			}
			if (!round.HasReceiver)
			{
				continue;
			}
			++s.Passes;
			s.LookAtReceiver += round.LookAtReceiver;
			s.ToFreeMan += round.ReceiverMarkerAway ? 1.f : 0.f;
			s.ToCrossing += round.ReceiverCrossing ? 1.f : 0.f;
			s.Left += round.Side < 0 ? 1.f : 0.f;
			s.Right += round.Side > 0 ? 1.f : 0.f;
			s.Backward += round.Backward ? 1.f : 0.f;
			s.Short += round.PassDistance < 1000.f ? 1.f : 0.f;
			s.Long += round.PassDistance > 2000.f ? 1.f : 0.f;
			s.DistanceMean += round.PassDistance;
		}
		const float n = (float)s.Rounds;
		s.Completed /= n;
		s.Intercepted /= n;
		s.Robbed /= n;
		s.TooSlow /= n;
		s.DecisionMean /= n;
		s.DecisionShare = decisionShare / n;
		s.CoverageMean /= n;
		s.LookedBehind /= n;
		if (kicks > 0)
		{
			s.PowerMean /= (float)kicks;
			s.LowPower /= (float)kicks;
		}
		if (s.Passes > 0)
		{
			const float p = (float)s.Passes;
			s.LookAtReceiver /= p;
			s.ToFreeMan /= p;
			s.ToCrossing /= p;
			s.Left /= p;
			s.Right /= p;
			s.Backward /= p;
			s.Short /= p;
			s.Long /= p;
			s.DistanceMean /= p;
		}
		return s;
	}

	std::string Describe(const PlayerSummary& s)
	{
		char text[1400];
		std::snprintf(text, sizeof(text),
			"Rounds: %d (passes to a team-mate: %d).\n"
			"Outcomes: completed %s, intercepted or nobody got it %s, tackled or stolen %s, too slow or caught %s.\n"
			"Decision: %.1f s on average (%s of the time on the clock).\n"
			"Kick power: %s of a full charge on average; weak kicks (under 30%%): %s.\n"
			"Looking around: his view swept %s of the circle on average; looked behind him in %s of rounds.\n"
			"Looked at the man he passed to for %s of the decision.\n"
			"Passes to a man whose marker was not looking at him: %s. To a man on a crossing run: %s.\n"
			"Direction: left %s, right %s, backward %s.\n"
			"Distance: short (under 10 m) %s, long (over 20 m) %s, %.1f m on average.",
			s.Rounds, s.Passes,
			Percent(s.Completed).c_str(), Percent(s.Intercepted).c_str(), Percent(s.Robbed).c_str(), Percent(s.TooSlow).c_str(),
			s.DecisionMean, Percent(s.DecisionShare).c_str(),
			Percent(s.PowerMean).c_str(), Percent(s.LowPower).c_str(),
			Percent(s.CoverageMean).c_str(), Percent(s.LookedBehind).c_str(),
			Percent(s.LookAtReceiver).c_str(),
			Percent(s.ToFreeMan).c_str(), Percent(s.ToCrossing).c_str(),
			Percent(s.Left).c_str(), Percent(s.Right).c_str(), Percent(s.Backward).c_str(),
			Percent(s.Short).c_str(), Percent(s.Long).c_str(), s.DistanceMean / 100.f);
		return text;
	}

	// ---------------------------------------------------------------------------------------------
	// Deciding
	// ---------------------------------------------------------------------------------------------

	DirectorDecision EndlessDirector::DecideByRules(const PlayerSummary& s, const EndlessDirectorSettings& settings, const std::vector<bool>& canTurn)
	{
		DirectorDecision decision;
		decision.Source = "rules";
		if (s.Rounds == 0)
		{
			return decision;
		}
		float score[kKnobCount] = {};
		std::string why;
		auto habit = [&](bool seen, const char* text, std::initializer_list<std::pair<int, float>> knobs)
		{
			if (!seen)
			{
				return;
			}
			why += (why.empty() ? "" : "; ") + std::string(text);
			for (const auto& [knob, weight] : knobs)
			{
				score[knob] += weight;
			}
		};
		const bool passes = s.Passes > 0;
		habit(s.CoverageMean < 0.35f || s.LookedBehind < 0.3f, "rarely looks around or behind", { { kSneakRange, 2.f }, { kSneakSpeed, 1.5f }, { kSneakCooldown, 1.f } });
		habit(s.PowerMean < 0.35f || s.LowPower > 0.5f, "weak passes", { { kEnemySpeed, 2.f }, { kTightMark, 1.5f }, { kCatchUp, 1.f } });
		habit(s.DecisionShare > 0.5f, "slow decisions", { { kCloseDown, 2.f }, { kTackle, 1.5f }, { kSneakCooldown, 1.f } });
		habit(s.DecisionShare < 0.25f, "very quick decisions", { { kReaction, 2.f }, { kPredict, 1.5f }, { kHeadTurn, 1.f } });
		habit(passes && s.LookAtReceiver > 0.5f, "looks at his receiver for long", { { kReadEyes, 2.f } });
		habit(passes && s.ToFreeMan > 0.4f, "finds men whose markers looked away", { { kShoulderCheck, 2.f }, { kGlanceLonger, 1.5f }, { kListenDelay, 1.f } });
		habit(passes && s.ToCrossing > 0.25f, "passes into crossing runs", { { kSwitchWithin, 2.f } });
		habit(passes && std::fabs(s.Left - s.Right) > 0.4f, "passes mostly to one side", { { kGapLean, 1.5f } });
		habit(passes && s.Short > 0.6f, "short passes", { { kTightMark, 1.f }, { kLaneBlocker, 1.5f } });
		habit(passes && s.Long > 0.4f, "long passes", { { kInterceptRange, 2.f }, { kVisionRange, 1.f } });
		habit(s.Completed >= 0.9f, "wins nearly every round", { { kEnemySpeed, 0.5f }, { kReaction, 0.5f } });

		// The strongest, that can still turn.
		std::vector<int> order;
		for (int knob = 0; knob < kKnobCount; ++knob)
		{
			if (score[knob] > 0.f && knob < (int)canTurn.size() && canTurn[(size_t)knob])
			{
				order.push_back(knob);
			}
		}
		std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return score[a] > score[b]; });
		const int maxSteps = std::max(settings.MaxStepsPerChange, 1);
		for (int knob : order)
		{
			if ((int)decision.Changes.size() >= std::max(settings.MaxChanges, 0))
			{
				break;
			}
			const int steps = score[knob] >= 2.f && s.Completed >= 0.85f ? std::min(2, maxSteps) : 1;
			decision.Changes.push_back({ knob, steps });
		}
		decision.Reason = why.empty() ? "no clear habit" : why;
		return decision;
	}

	void EndlessDirector::CapByFailure(const PlayerSummary& summary, DirectorDecision& decision)
	{
		const float failed = summary.Failed();
		if (failed >= 0.5f)
		{
			decision.Changes.clear();
			decision.Reason += " (no change: he lost " + Percent(failed) + " of the rounds)";
		}
		else if (failed >= 0.3f && !decision.Changes.empty())
		{
			decision.Changes.resize(1);
			decision.Changes[0].Steps = 1;
			decision.Reason += " (one step only: he lost " + Percent(failed) + " of the rounds)";
		}
	}

	bool EndlessDirector::ParseAnswer(const std::string& text, const EndlessDirectorSettings& settings, const std::vector<bool>& canTurn, DirectorDecision& out, std::string& error)
	{
		// The JSON object in the text (a model may wrap it).
		const size_t open = text.find('{');
		const size_t close = text.rfind('}');
		if (open == std::string::npos || close == std::string::npos || close < open)
		{
			error = "no JSON in the answer";
			return false;
		}
		Json answer;
		if (!ParseJson(text.substr(open, close - open + 1), answer, error))
		{
			return false;
		}
		const Json& changes = JsonGet(answer, "changes");
		if (!changes.is_array())
		{
			error = "no \"changes\" list";
			return false;
		}
		out = DirectorDecision();
		const int maxSteps = std::max(settings.MaxStepsPerChange, 1);
		for (size_t i = 0; i < changes.size(); ++i)
		{
			const Json& change = JsonAt(changes, i);
			const Json& id = JsonGet(change, "knob");
			const Json& steps = JsonGet(change, "steps");
			if (!id.is_string() || !steps.is_number())
			{
				continue;
			}
			const int knob = FindKnob(id.get<std::string>());
			const bool known = knob >= 0 && knob < (int)canTurn.size() && canTurn[(size_t)knob];
			const bool again = std::any_of(out.Changes.begin(), out.Changes.end(), [&](const DirectorChange& c) { return c.Knob == knob; });
			if (!known || again || (int)out.Changes.size() >= std::max(settings.MaxChanges, 0))
			{
				continue;	// not one it may turn, twice, or one too many: dropped
			}
			out.Changes.push_back({ knob, std::clamp((int)std::lround(steps.get<double>()), 1, maxSteps) });
		}
		const Json& reason = JsonGet(answer, "reason");
		out.Reason = reason.is_string() ? reason.get<std::string>().substr(0, 240) : std::string();
		out.Source = "AI";
		return true;
	}

	std::vector<bool> EndlessDirector::GetCanTurn(AiManagerComponent& ai, GameManagerComponent& game) const
	{
		std::vector<bool> can((size_t)kKnobCount, false);
		for (int knob = 0; knob < kKnobCount; ++knob)
		{
			can[(size_t)knob] = CanTurn(knob, ai, game);
		}
		return can;
	}

	std::string EndlessDirector::MakeSystemPrompt(const EndlessDirectorSettings& settings, AiManagerComponent& ai, GameManagerComponent& game, const std::vector<bool>& canTurn) const
	{
		char line[512];
		std::snprintf(line, sizeof(line),
			"You tune the opponents in a football passing game so that it gets harder for this player, aimed at his habits.\n"
			"You get how he played the last rounds, and the knobs you may turn. Choose at most %d knobs, each by 1 step "
			"(or %d steps when the habit is strong and he wins easily). Choose only knobs whose 'use when' matches what "
			"the figures show. If he already loses many rounds, choose fewer or none.\n"
			"Answer with JSON only: {\"changes\":[{\"knob\":\"<id>\",\"steps\":1}],\"reason\":\"<one short sentence>\"}\n"
			"Knobs:\n",
			std::max(settings.MaxChanges, 0), std::max(settings.MaxStepsPerChange, 1));
		std::string prompt = line;
		for (int knob = 0; knob < kKnobCount; ++knob)
		{
			if (!canTurn[(size_t)knob])
			{
				continue;
			}
			const KnobInfo& info = kKnobs[knob];
			std::snprintf(line, sizeof(line), "- %s: %s. Use when %s. (now %g, limit %g)\n", info.Id, info.Effect, info.UseWhen,
				GetKnobValue(knob, ai, game), info.Limit);
			prompt += line;
		}
		return prompt;
	}

	std::string EndlessDirector::MakeGrammar(const EndlessDirectorSettings& settings, const std::vector<bool>& canTurn)
	{
		// GBNF: only the JSON above, only knobs that can turn, at most MaxChanges, steps 1..MaxStepsPerChange.
		std::string knobs;
		for (int knob = 0; knob < kKnobCount; ++knob)
		{
			if (canTurn[(size_t)knob])
			{
				knobs += (knobs.empty() ? "" : " | ") + std::string("\"\\\"") + kKnobs[knob].Id + "\\\"\"";
			}
		}
		const int maxChanges = std::max(settings.MaxChanges, 1);
		std::string list = "change";
		for (int i = 1; i < maxChanges; ++i)
		{
			list += " (\",\" ws change)?";
		}
		const int maxSteps = std::clamp(settings.MaxStepsPerChange, 1, 9);
		std::string grammar;
		grammar += "root ::= \"{\" ws \"\\\"changes\\\"\" ws \":\" ws \"[\" ws list? ws \"]\" ws \",\" ws \"\\\"reason\\\"\" ws \":\" ws string ws \"}\"\n";
		grammar += "list ::= " + list + "\n";
		grammar += "change ::= \"{\" ws \"\\\"knob\\\"\" ws \":\" ws knob ws \",\" ws \"\\\"steps\\\"\" ws \":\" ws steps ws \"}\"\n";
		grammar += "knob ::= " + knobs + "\n";
		grammar += "steps ::= [1-" + std::to_string(maxSteps) + "]\n";
		grammar += "string ::= \"\\\"\" [^\"\\\\\\n]* \"\\\"\"\n";
		grammar += "ws ::= \" \"?\n";
		return grammar;
	}

	// ---------------------------------------------------------------------------------------------
	// The flow
	// ---------------------------------------------------------------------------------------------

	void EndlessDirector::Reset(AiManagerComponent* ai, GameManagerComponent& game)
	{
		m_Llm.Model->Cancel();
		if (m_HasBase && ai != nullptr)
		{
			for (int knob = 0; knob < kKnobCount; ++knob)
			{
				const std::vector<float*> targets = GetTargets(knob, *ai, game);
				const std::vector<float>& base = m_Base[(size_t)knob];
				for (size_t i = 0; i < targets.size() && i < base.size(); ++i)
				{
					*targets[i] = base[i];
				}
			}
		}
		m_HasBase = false;
		m_Base.clear();
		m_Rounds.clear();
		m_Phase = Phase::Recording;
		m_Staged = DirectorDecision();
		m_Last = DirectorDecision();
		m_LastSummary.clear();
		m_LastAnswer.clear();
		m_Batch = 0;
		m_StepsTaken.assign((size_t)kKnobCount, 0);
		m_History.clear();
	}

	void EndlessDirector::AddRound(const RoundRecord& round, AiManagerComponent& ai, GameManagerComponent& game)
	{
		const EndlessDirectorSettings& settings = ai.Director;
		if (!settings.Enabled || m_Phase != Phase::Recording)
		{
			return;	// off, or a decision is on its way: this round is not counted (the next batch starts after it)
		}
		m_Rounds.push_back(round);
		if ((int)m_Rounds.size() >= std::max(settings.LevelsPerBatch, 1))
		{
			Decide(ai, game);
		}
	}

	void EndlessDirector::DecideNow(AiManagerComponent& ai, GameManagerComponent& game)
	{
		if (m_Phase == Phase::Recording && !m_Rounds.empty())
		{
			Decide(ai, game);
		}
	}

	void EndlessDirector::Decide(AiManagerComponent& ai, GameManagerComponent& game)
	{
		const EndlessDirectorSettings& settings = ai.Director;
		m_Summary = Summarize(m_Rounds);
		m_LastSummary = Describe(m_Summary);
		m_LastAnswer.clear();
		const std::vector<bool> canTurn = GetCanTurn(ai, game);
		const bool anything = std::any_of(canTurn.begin(), canTurn.end(), [](bool can) { return can; });
		if (settings.UseLlm && LlmDirector::IsCompiledIn() && anything && settings.MaxChanges > 0)
		{
			const std::string system = MakeSystemPrompt(settings, ai, game, canTurn);
			if (m_Llm.Model->Start(settings.ModelPath, settings.Threads, system, m_LastSummary, MakeGrammar(settings, canTurn), std::max(settings.MaxTokens, 32)))
			{
				m_Phase = Phase::Waiting;
				m_AskedAt = RealSeconds();
				GE_LOG("AI director: asking the model about %d rounds", (int)m_Rounds.size());
				return;
			}
		}
		DirectorDecision decision = DecideByRules(m_Summary, settings, canTurn);
		if (settings.UseLlm)
		{
			decision.Source = !LlmDirector::IsCompiledIn() ? "rules (built without llama.cpp)" : "rules";
		}
		Stage(std::move(decision));
	}

	void EndlessDirector::Update(AiManagerComponent& ai, GameManagerComponent& game)
	{
		if (m_Phase != Phase::Waiting)
		{
			return;
		}
		const EndlessDirectorSettings& settings = ai.Director;
		std::string text;
		std::string error;
		const LlmDirector::Status status = m_Llm.Model->Poll(text, error);
		if (status == LlmDirector::Status::Running)
		{
			if (RealSeconds() - m_AskedAt > (double)std::max(settings.TimeoutSeconds, 1.f))
			{
				m_Llm.Model->Cancel();	// it ends as Failed; the rules decide now
				DirectorDecision decision = DecideByRules(m_Summary, settings, GetCanTurn(ai, game));
				decision.Source = "rules (AI: too slow)";
				Stage(std::move(decision));
			}
			return;
		}
		if (status == LlmDirector::Status::Idle)
		{
			// Nothing running for this copy (made while another was waiting): the rules decide.
			DirectorDecision decision = DecideByRules(m_Summary, settings, GetCanTurn(ai, game));
			decision.Source = "rules (AI: no answer)";
			Stage(std::move(decision));
			return;
		}
		m_LastAnswer = text;
		const std::vector<bool> canTurn = GetCanTurn(ai, game);
		DirectorDecision decision;
		std::string parseError;
		if (status == LlmDirector::Status::Done && ParseAnswer(text, settings, canTurn, decision, parseError))
		{
			Stage(std::move(decision));
			return;
		}
		decision = DecideByRules(m_Summary, settings, canTurn);
		decision.Source = "rules (AI: " + (status == LlmDirector::Status::Failed ? error : parseError) + ")";
		Stage(std::move(decision));
	}

	void EndlessDirector::Stage(DirectorDecision decision)
	{
		CapByFailure(m_Summary, decision);
		m_Staged = std::move(decision);
		m_Last = m_Staged;
		m_Phase = Phase::Staged;
		GE_LOG("AI director (%s): %d change(s). %s", m_Staged.Source.c_str(), (int)m_Staged.Changes.size(), m_Staged.Reason.c_str());
	}

	void EndlessDirector::OnLevelStart(AiManagerComponent& ai, GameManagerComponent& game)
	{
		if (m_Phase != Phase::Staged)
		{
			return;
		}
		Apply(ai, game);
		m_Rounds.clear();	// the record starts again from this round
		m_Phase = Phase::Recording;
	}

	void EndlessDirector::Apply(AiManagerComponent& ai, GameManagerComponent& game)
	{
		if (m_StepsTaken.size() != (size_t)kKnobCount)
		{
			m_StepsTaken.assign((size_t)kKnobCount, 0);
		}
		if (!m_HasBase)
		{
			// Every knob as it was before the run's first change, to put back afterwards.
			m_Base.assign((size_t)kKnobCount, {});
			for (int knob = 0; knob < kKnobCount; ++knob)
			{
				for (const float* value : GetTargets(knob, ai, game))
				{
					m_Base[(size_t)knob].push_back(*value);
				}
			}
			m_HasBase = true;
		}
		++m_Batch;
		for (const DirectorChange& change : m_Staged.Changes)
		{
			if (change.Knob < 0 || change.Knob >= kKnobCount || change.Steps <= 0)
			{
				continue;
			}
			const KnobInfo& info = kKnobs[change.Knob];
			const std::vector<float*> targets = GetTargets(change.Knob, ai, game);
			if (targets.empty())
			{
				continue;
			}
			const float from = *targets.front();
			for (float* value : targets)
			{
				*value = Turned(info, *value, change.Steps);
			}
			// Glances: the shortest never longer than the longest.
			if (change.Knob == kGlanceLonger)
			{
				for (AiProfile& level : ai.Levels)
				{
					level.GlanceMin = std::min(level.GlanceMin, level.GlanceMax);
				}
			}
			m_StepsTaken[(size_t)change.Knob] += change.Steps;
			m_History.push_back({ m_Batch, info.Label, from, *targets.front(), change.Steps, m_Staged.Reason, m_Staged.Source });
		}
		ai.OnValidate();
		m_Staged = DirectorDecision();
	}
}
