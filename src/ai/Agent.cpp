#include "ai/Agent.h"

namespace ge::ai
{
	void Agent::SetTree(const BehaviorTree* tree)
	{
		m_Tree = tree;
		Reset();
	}

	void Agent::Reset()
	{
		m_States.assign(m_Tree != nullptr ? m_Tree->GetNodes().size() : 0, NodeState());
		Board.Clear();
		Senses.Forget();
		m_ThinkCount = 0;
		m_LastResult = Status::Failure;
	}

	Status Agent::Think(const void* world, float deltaSeconds, double time)
	{
		if (m_Tree == nullptr)
		{
			return Status::Failure;
		}
		if (m_States.size() != m_Tree->GetNodes().size())
		{
			m_States.assign(m_Tree->GetNodes().size(), NodeState());
		}
		++m_ThinkCount;
		m_LastThinkTime = time;
		TickContext context(*this, world, deltaSeconds, time);
		m_LastResult = m_Tree->Tick(context);
		return m_LastResult;
	}
}
