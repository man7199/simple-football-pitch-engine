#pragma once

#include "ai/BehaviorTree.h"
#include "ai/Blackboard.h"
#include "ai/Perception.h"

#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace ge::ai
{
	/**
	 * One thinking thing: a behaviour tree (shared with others of its kind) plus everything that is its
	 * own: which nodes are running, its blackboard, its senses and memory, and its own random numbers.
	 *
	 * Think() only touches the agent itself and reads the world it is given, so different agents can
	 * think on different threads at once (JobSystem::ParallelFor), and the result is the same as one
	 * after another. Its own random generator (seeded per agent) keeps it that way: a shared one would
	 * hand out numbers in whatever order the threads happened to ask.
	 */
	class Agent
	{
	public:
		/** Uses the tree from now on; forgets the old tree's running nodes and the blackboard. */
		void SetTree(const BehaviorTree* tree);
		const BehaviorTree* GetTree() const { return m_Tree; }
		/** Back to a fresh start: nothing running, empty blackboard, nothing known. */
		void Reset();

		/** One think: walks the tree. world is the game's snapshot, read-only (TickContext::GetWorld). */
		Status Think(const void* world, float deltaSeconds, double time);

		NodeState& GetNodeState(uint16_t index) { return m_States[index]; }
		const std::vector<NodeState>& GetNodeStates() const { return m_States; }
		/** Thinks so far; a node ticked in the last think has NodeState::LastTickFrame equal to this. */
		uint32_t GetThinkCount() const { return m_ThinkCount; }
		Status GetLastResult() const { return m_LastResult; }
		/** The clock of the last think (its senses' time: the debugger asks them "now" at this time). */
		double GetLastThinkTime() const { return m_LastThinkTime; }

		Blackboard Board;
		Perception Senses;
		std::mt19937 Random;
		std::string DebugName;		// shown by the AI debugger
		std::string DebugNote;		// the game's line for the AI debugger: what it is doing as one of its team

	private:
		const BehaviorTree* m_Tree = nullptr;
		std::vector<NodeState> m_States;
		uint32_t m_ThinkCount = 0;
		double m_LastThinkTime = 0.0;
		Status m_LastResult = Status::Failure;
	};

	/**
	 * Implemented by components that have an agent, so the engine's AI debugger can find every agent in
	 * a scene without knowing the game's component types.
	 */
	class AgentOwner
	{
	public:
		virtual ~AgentOwner() = default;
		virtual const Agent* GetAiAgent() const = 0;
	};
}
