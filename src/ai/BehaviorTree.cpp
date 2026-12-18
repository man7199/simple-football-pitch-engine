#include "ai/BehaviorTree.h"

#include "ai/Agent.h"
#include "ai/NodeLibrary.h"

namespace ge::ai
{
	// ---------------------------------------------------------------------------------------------
	// Ticking
	// ---------------------------------------------------------------------------------------------

	Status BehaviorTree::Tick(TickContext& context) const
	{
		if (m_Nodes.empty())
		{
			return Status::Failure;
		}
		return TickNode(0, context);
	}

	Status BehaviorTree::TickNode(uint16_t index, TickContext& context) const
	{
		const Node& node = m_Nodes[index];
		NodeState& state = context.Self.GetNodeState(index);
		state.LastTickFrame = context.Self.GetThinkCount();

		Status result = Status::Failure;
		switch (node.Kind)
		{
		case NodeKind::Selector:
			for (size_t i = 0; i < node.Children.size(); ++i)
			{
				result = TickNode(node.Children[i], context);
				if (result != Status::Failure)
				{
					// This child is in charge now: anything lower down that was running stops.
					AbortChildrenAfter(node, i, context);
					break;
				}
			}
			break;

		case NodeKind::Sequence:
			result = Status::Success;
			for (size_t i = 0; i < node.Children.size(); ++i)
			{
				result = TickNode(node.Children[i], context);
				if (result != Status::Success)
				{
					AbortChildrenAfter(node, i, context);
					break;
				}
			}
			break;

		case NodeKind::Parallel:
			result = TickNode(node.Children[0], context);
			for (size_t i = 1; i < node.Children.size(); ++i)
			{
				TickNode(node.Children[i], context);
			}
			if (result != Status::Running)
			{
				// The main child has finished: the ones alongside it stop with it.
				for (size_t i = 1; i < node.Children.size(); ++i)
				{
					Abort(node.Children[i], context);
				}
			}
			break;

		case NodeKind::If:
			if (node.Condition(context))
			{
				result = TickNode(node.Children[0], context);
			}
			else
			{
				Abort(node.Children[0], context);
				result = Status::Failure;
			}
			break;

		case NodeKind::Inverter:
			result = TickNode(node.Children[0], context);
			if (result != Status::Running)
			{
				result = result == Status::Success ? Status::Failure : Status::Success;
			}
			break;

		case NodeKind::Succeeder:
			result = TickNode(node.Children[0], context);
			if (result == Status::Failure)
			{
				result = Status::Success;
			}
			break;

		case NodeKind::Cooldown:
			if (context.Time < state.CooldownUntil)
			{
				Abort(node.Children[0], context);
				result = Status::Failure;
			}
			else
			{
				result = TickNode(node.Children[0], context);
				if (result != Status::Running)
				{
					state.CooldownUntil = context.Time + node.Seconds;
				}
			}
			break;

		case NodeKind::Condition:
			result = node.Condition(context) ? Status::Success : Status::Failure;
			break;

		case NodeKind::Action:
			if (!state.Running)
			{
				state.StartTime = context.Time;
			}
			context.m_FirstTick = !state.Running;
			context.m_ActionStart = state.StartTime;
			result = node.Action(context);
			break;
		}

		// Re-fetched: ticking children does not move states (fixed size), but keep it obviously right.
		NodeState& after = context.Self.GetNodeState(index);
		after.Running = result == Status::Running;
		after.LastStatus = result;
		return result;
	}

	void BehaviorTree::Abort(uint16_t index, TickContext& context) const
	{
		const uint16_t end = m_Nodes[index].SubtreeEnd;
		for (uint16_t i = index; i < end; ++i)
		{
			NodeState& state = context.Self.GetNodeState(i);
			state.Running = false;
		}
	}

	void BehaviorTree::AbortChildrenAfter(const Node& node, size_t position, TickContext& context) const
	{
		for (size_t i = position + 1; i < node.Children.size(); ++i)
		{
			if (context.Self.GetNodeState(node.Children[i]).Running)
			{
				Abort(node.Children[i], context);
			}
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Node kinds
	// ---------------------------------------------------------------------------------------------

	bool IsComposite(NodeKind kind)
	{
		return kind == NodeKind::Selector || kind == NodeKind::Sequence || kind == NodeKind::Parallel;
	}

	bool IsDecorator(NodeKind kind)
	{
		return kind == NodeKind::If || kind == NodeKind::Inverter || kind == NodeKind::Succeeder || kind == NodeKind::Cooldown;
	}

	bool IsLeaf(NodeKind kind)
	{
		return kind == NodeKind::Condition || kind == NodeKind::Action;
	}

	bool UsesCondition(NodeKind kind)
	{
		return kind == NodeKind::Condition || kind == NodeKind::If;
	}

	bool UsesAction(NodeKind kind)
	{
		return kind == NodeKind::Action;
	}

	namespace
	{
		struct KindName
		{
			NodeKind Kind;
			const char* Name;
		};
		const KindName kKindNames[] = {
			{ NodeKind::Selector, "Selector" }, { NodeKind::Sequence, "Sequence" }, { NodeKind::Parallel, "Parallel" },
			{ NodeKind::If, "If" }, { NodeKind::Inverter, "Inverter" }, { NodeKind::Succeeder, "Succeeder" },
			{ NodeKind::Cooldown, "Cooldown" }, { NodeKind::Condition, "Condition" }, { NodeKind::Action, "Action" },
		};
	}

	const char* ToString(NodeKind kind)
	{
		for (const KindName& entry : kKindNames)
		{
			if (entry.Kind == kind)
			{
				return entry.Name;
			}
		}
		return "?";
	}

	bool ParseNodeKind(const std::string& text, NodeKind& out)
	{
		for (const KindName& entry : kKindNames)
		{
			if (text == entry.Name)
			{
				out = entry.Kind;
				return true;
			}
		}
		return false;
	}

	// ---------------------------------------------------------------------------------------------
	// Building
	// ---------------------------------------------------------------------------------------------

	TreeBuilder::TreeBuilder(std::string treeName, const NodeLibrary* library)
		: m_Tree(std::make_unique<BehaviorTree>())
		, m_Library(library)
	{
		m_Tree->m_Name = std::move(treeName);
	}

	void TreeBuilder::Fail(std::string why)
	{
		if (!m_Broken)
		{
			m_Error = std::move(why);	// the first problem is the one to fix
		}
		m_Broken = true;
	}

	uint16_t TreeBuilder::Add(NodeKind kind, std::string name)
	{
		std::vector<Node>& nodes = m_Tree->m_Nodes;
		if (nodes.size() >= 0xFFFF || (!nodes.empty() && m_Open.empty()))
		{
			Fail(nodes.size() >= 0xFFFF ? "too many nodes" : "\"" + name + "\" is a second root (one more End() than scopes)");
			return 0;
		}
		const uint16_t index = (uint16_t)nodes.size();
		Node node;
		node.Kind = kind;
		node.Name = std::move(name);
		node.Depth = (uint16_t)m_Open.size();
		nodes.push_back(std::move(node));

		if (!m_Open.empty())
		{
			Node& parent = nodes[m_Open.back()];
			if (IsDecorator(parent.Kind) && !parent.Children.empty())
			{
				Fail("\"" + parent.Name + "\" (" + ToString(parent.Kind) + ") takes exactly one child");
			}
			parent.Children.push_back(index);
		}
		return index;
	}

	TreeBuilder& TreeBuilder::Selector(std::string name) { m_Open.push_back(Add(NodeKind::Selector, std::move(name))); return *this; }
	TreeBuilder& TreeBuilder::Sequence(std::string name) { m_Open.push_back(Add(NodeKind::Sequence, std::move(name))); return *this; }
	TreeBuilder& TreeBuilder::Parallel(std::string name) { m_Open.push_back(Add(NodeKind::Parallel, std::move(name))); return *this; }
	TreeBuilder& TreeBuilder::Inverter(std::string name) { m_Open.push_back(Add(NodeKind::Inverter, std::move(name))); return *this; }
	TreeBuilder& TreeBuilder::Succeeder(std::string name) { m_Open.push_back(Add(NodeKind::Succeeder, std::move(name))); return *this; }

	TreeBuilder& TreeBuilder::If(std::string name, ConditionFunction condition)
	{
		const uint16_t index = Add(NodeKind::If, std::move(name));
		m_Tree->m_Nodes[index].Condition = std::move(condition);
		m_Open.push_back(index);
		return *this;
	}

	TreeBuilder& TreeBuilder::Cooldown(std::string name, float seconds)
	{
		const uint16_t index = Add(NodeKind::Cooldown, std::move(name));
		m_Tree->m_Nodes[index].Seconds = seconds;
		m_Open.push_back(index);
		return *this;
	}

	TreeBuilder& TreeBuilder::Condition(std::string name, ConditionFunction condition)
	{
		const uint16_t index = Add(NodeKind::Condition, std::move(name));
		m_Tree->m_Nodes[index].Condition = std::move(condition);
		m_Tree->m_Nodes[index].SubtreeEnd = (uint16_t)(index + 1);
		return *this;
	}

	TreeBuilder& TreeBuilder::Action(std::string name, ActionFunction action)
	{
		const uint16_t index = Add(NodeKind::Action, std::move(name));
		m_Tree->m_Nodes[index].Action = std::move(action);
		m_Tree->m_Nodes[index].SubtreeEnd = (uint16_t)(index + 1);
		return *this;
	}

	TreeBuilder& TreeBuilder::End()
	{
		if (m_Open.empty())
		{
			Fail("End() without an open scope");
			return *this;
		}
		Node& node = m_Tree->m_Nodes[m_Open.back()];
		node.SubtreeEnd = (uint16_t)m_Tree->m_Nodes.size();
		if (node.Children.empty())
		{
			Fail("\"" + node.Name + "\" (" + ToString(node.Kind) + ") has no child");
		}
		m_Open.pop_back();
		return *this;
	}

	TreeBuilder& TreeBuilder::If(std::string name, const char* function)
	{
		const NodeFunction* found = m_Library != nullptr ? m_Library->FindCondition(function) : nullptr;
		if (found == nullptr)
		{
			Fail("\"" + name + "\": no condition called " + function);
		}
		If(name, found != nullptr ? found->Condition : ConditionFunction());
		m_Tree->m_Nodes.back().Function = function;
		return *this;
	}

	TreeBuilder& TreeBuilder::Condition(std::string name, const char* function)
	{
		const NodeFunction* found = m_Library != nullptr ? m_Library->FindCondition(function) : nullptr;
		if (found == nullptr)
		{
			Fail("\"" + name + "\": no condition called " + function);
		}
		Condition(name, found != nullptr ? found->Condition : ConditionFunction());
		m_Tree->m_Nodes.back().Function = function;
		return *this;
	}

	TreeBuilder& TreeBuilder::Action(std::string name, const char* function)
	{
		const NodeFunction* found = m_Library != nullptr ? m_Library->FindAction(function) : nullptr;
		if (found == nullptr)
		{
			Fail("\"" + name + "\": no action called " + function);
		}
		Action(name, found != nullptr ? found->Action : ActionFunction());
		m_Tree->m_Nodes.back().Function = function;
		return *this;
	}

	std::unique_ptr<BehaviorTree> TreeBuilder::Build()
	{
		if (!m_Broken && !m_Open.empty())
		{
			Fail("\"" + m_Tree->m_Nodes[m_Open.back()].Name + "\" is still open (missing End())");
		}
		if (!m_Broken && m_Tree->m_Nodes.empty())
		{
			Fail("the tree is empty");
		}
		if (m_Broken)
		{
			return nullptr;
		}
		return std::move(m_Tree);
	}

	// ---------------------------------------------------------------------------------------------
	// Context
	// ---------------------------------------------------------------------------------------------

	TickContext::TickContext(Agent& self, const void* world, float deltaSeconds, double time)
		: Self(self), Board(self.Board), World(world), DeltaSeconds(deltaSeconds), Time(time)
	{
	}

	std::mt19937& TickContext::Random()
	{
		return Self.Random;
	}
}
