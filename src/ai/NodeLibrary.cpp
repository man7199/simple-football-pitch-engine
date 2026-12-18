#include "ai/NodeLibrary.h"

namespace ge::ai
{
	namespace
	{
		NodeFunction* Find(std::vector<NodeFunction>& list, const std::string& name)
		{
			for (NodeFunction& function : list)
			{
				if (function.Name == name)
				{
					return &function;
				}
			}
			return nullptr;
		}

		const NodeFunction* Find(const std::vector<NodeFunction>& list, const std::string& name)
		{
			for (const NodeFunction& function : list)
			{
				if (function.Name == name)
				{
					return &function;
				}
			}
			return nullptr;
		}
	}

	void NodeLibrary::AddCondition(std::string name, ConditionFunction function, std::string description)
	{
		NodeFunction entry;
		entry.Name = std::move(name);
		entry.Description = std::move(description);
		entry.Condition = std::move(function);
		if (NodeFunction* existing = Find(m_Conditions, entry.Name))
		{
			*existing = std::move(entry);
			return;
		}
		m_Conditions.push_back(std::move(entry));
	}

	void NodeLibrary::AddAction(std::string name, ActionFunction function, std::string description)
	{
		NodeFunction entry;
		entry.Name = std::move(name);
		entry.Description = std::move(description);
		entry.Action = std::move(function);
		if (NodeFunction* existing = Find(m_Actions, entry.Name))
		{
			*existing = std::move(entry);
			return;
		}
		m_Actions.push_back(std::move(entry));
	}

	const NodeFunction* NodeLibrary::FindCondition(const std::string& name) const
	{
		return Find(m_Conditions, name);
	}

	const NodeFunction* NodeLibrary::FindAction(const std::string& name) const
	{
		return Find(m_Actions, name);
	}
}
