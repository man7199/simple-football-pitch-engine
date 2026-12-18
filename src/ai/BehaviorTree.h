#pragma once

#include "ai/Blackboard.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace ge::ai
{
	class Agent;
	class NodeLibrary;
	class TickContext;

	/** What a node reports when it is ticked. */
	enum class Status : uint8_t
	{
		Success,
		Failure,
		Running		// not finished: tick me again next frame
	};

	enum class NodeKind : uint8_t
	{
		// Composites (several children)
		Selector,	// tries children in order; the first that does not fail wins (a priority list)
		Sequence,	// runs children in order; stops at the first that does not succeed
		Parallel,	// ticks every child; the result is the first child's, the others run alongside it
		// Decorators (one child)
		If,			// the child only while a condition holds
		Inverter,	// Success <-> Failure
		Succeeder,	// Failure -> Success
		Cooldown,	// once the child has finished, fails for a number of seconds
		// Leaves
		Condition,	// a yes/no question about the world or the blackboard
		Action		// does something; may take several frames (Running)
	};

	using ConditionFunction = std::function<bool(TickContext&)>;
	using ActionFunction = std::function<Status(TickContext&)>;

	/** One node of a tree. Nodes are stored depth first, so a node's subtree is one range of indices. */
	struct Node
	{
		NodeKind Kind = NodeKind::Action;
		std::string Name;
		std::vector<uint16_t> Children;
		uint16_t SubtreeEnd = 0;	// one past the last node of this node's subtree
		uint16_t Depth = 0;
		ConditionFunction Condition;	// Condition, If
		ActionFunction Action;			// Action
		std::string Function;			// Condition, If, Action: the function's name in a NodeLibrary (empty
										// when the tree was built from a function directly)
		float Seconds = 0.f;			// Cooldown
	};

	/** Composites take any number of children, decorators exactly one, leaves none. */
	bool IsComposite(NodeKind kind);
	bool IsDecorator(NodeKind kind);
	bool IsLeaf(NodeKind kind);
	/** Condition and If call a condition function, Action an action function, the rest none. */
	bool UsesCondition(NodeKind kind);
	bool UsesAction(NodeKind kind);
	/** "Selector", "Sequence", ... (the names in tree files). */
	const char* ToString(NodeKind kind);
	bool ParseNodeKind(const std::string& text, NodeKind& out);

	/** One agent's state for one node: the tree is shared, this is per agent. */
	struct NodeState
	{
		bool Running = false;			// returned Running last time it was ticked
		Status LastStatus = Status::Failure;
		uint32_t LastTickFrame = 0;		// the agent's think count when this node was last ticked
		double StartTime = 0.0;			// Action: when it started running
		double CooldownUntil = 0.0;		// Cooldown
	};

	/**
	 * A behaviour tree: how an agent decides what to do, as a tree of small nodes that is walked from
	 * the root every time the agent thinks ("ticks").
	 *
	 * Why a tree and not a state machine: a state machine needs a transition for every pair of states
	 * that can follow each other, and they multiply as behaviours are added. In a tree, priorities are
	 * the order of a Selector's children: "intercept a pass if one is coming, else close down, else
	 * hold the mark". Adding a behaviour is adding a branch where its priority belongs.
	 *
	 * Reactive: composites start again from their first child on every tick, so the conditions in front
	 * of a running action are checked every frame, and the action is dropped (aborted) the moment one
	 * fails or a higher-priority branch becomes possible. (UE calls this "observer aborts".) An action
	 * that is aborted simply stops being ticked; its state is reset, so it starts fresh next time.
	 *
	 * Shared and immutable: the tree only holds the structure and the functions. Everything that
	 * changes (which node is running, timers, the blackboard) lives in each Agent. So one tree serves
	 * every bot of a kind, and the bots can think at the same time on different threads.
	 */
	class BehaviorTree
	{
	public:
		const std::string& GetName() const { return m_Name; }
		const std::vector<Node>& GetNodes() const { return m_Nodes; }

		/** Walks the tree from the root for this agent. */
		Status Tick(TickContext& context) const;

	private:
		friend class TreeBuilder;
		Status TickNode(uint16_t index, TickContext& context) const;
		/** Stops whatever is running in the node's subtree. */
		void Abort(uint16_t index, TickContext& context) const;
		/** Aborts the composite's children after position (the one now in charge), if they were running. */
		void AbortChildrenAfter(const Node& node, size_t position, TickContext& context) const;

		std::string m_Name;
		std::vector<Node> m_Nodes;
	};

	/**
	 * Builds a tree in code, indented the way it reads:
	 *
	 *   TreeBuilder b("Opponent");
	 *   b.Selector("Root");
	 *       b.Sequence("Intercept");
	 *           b.Condition("Pass coming", ...);
	 *           b.Action("Run to the ball's path", ...);
	 *       b.End();
	 *       b.Action("Hold the mark", ...);
	 *   b.End();
	 *   std::unique_ptr<BehaviorTree> tree = b.Build();
	 *
	 * Composites and decorators open a scope that End() closes; leaves do not. Decorators take exactly
	 * one child.
	 *
	 * With a NodeLibrary the functions can be given by their registered names, which the nodes keep, so
	 * the tree can be shown, edited and saved as data (TreeAsset):
	 *
	 *   TreeBuilder b("Opponent", &library);
	 *   b.Condition("Pass coming", "HasSeenPassComing");
	 */
	class TreeBuilder
	{
	public:
		explicit TreeBuilder(std::string treeName, const NodeLibrary* library = nullptr);

		TreeBuilder& Selector(std::string name);
		TreeBuilder& Sequence(std::string name);
		TreeBuilder& Parallel(std::string name);
		TreeBuilder& If(std::string name, ConditionFunction condition);
		TreeBuilder& Inverter(std::string name);
		TreeBuilder& Succeeder(std::string name);
		TreeBuilder& Cooldown(std::string name, float seconds);
		TreeBuilder& Condition(std::string name, ConditionFunction condition);
		TreeBuilder& Action(std::string name, ActionFunction action);
		/** By name, from the library given to the constructor (an unknown name breaks the build). */
		TreeBuilder& If(std::string name, const char* function);
		TreeBuilder& Condition(std::string name, const char* function);
		TreeBuilder& Action(std::string name, const char* function);
		TreeBuilder& End();

		/** The finished tree; null if a scope is still open, a decorator has no child, or a name is unknown. */
		std::unique_ptr<BehaviorTree> Build();
		/** Why Build returned null (empty when it did not). */
		const std::string& GetError() const { return m_Error; }

	private:
		uint16_t Add(NodeKind kind, std::string name);
		void Fail(std::string why);
		std::unique_ptr<BehaviorTree> m_Tree;
		const NodeLibrary* m_Library = nullptr;
		std::vector<uint16_t> m_Open;	// composites and decorators still taking children
		bool m_Broken = false;
		std::string m_Error;
	};

	/** What a node's functions get: the agent, its blackboard, the time, and the world it thinks about. */
	class TickContext
	{
	public:
		TickContext(Agent& self, const void* world, float deltaSeconds, double time);

		Agent& Self;
		Blackboard& Board;
		const void* const World;
		const float DeltaSeconds;
		const double Time;

		/** The world snapshot the game handed to Agent::Think, as its real type. */
		template <typename T>
		const T& GetWorld() const { return *static_cast<const T*>(World); }

		/** Actions: true on the first tick of a run (set things up), false while it keeps running. */
		bool IsFirstTick() const { return m_FirstTick; }
		/** Actions: seconds since this run of the action started. */
		float GetTimeInAction() const { return (float)(Time - m_ActionStart); }

		std::mt19937& Random();

	private:
		friend class BehaviorTree;
		bool m_FirstTick = false;
		double m_ActionStart = 0.0;
	};
}
