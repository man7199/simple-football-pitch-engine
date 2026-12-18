#pragma once

#include "ai/BehaviorTree.h"

#include <string>
#include <vector>

namespace ge::ai
{
	/** A condition or action function the game made available by name. */
	struct NodeFunction
	{
		std::string Name;			// what tree files and the editor call it, e.g. "ShouldTackle"
		std::string Description;	// one line for the editor
		ConditionFunction Condition;	// set for conditions
		ActionFunction Action;			// set for actions
	};

	/**
	 * The game's conditions and actions, by name: what a tree made in the editor or loaded from a file
	 * can use. The logic stays in C++; a tree only arranges these functions (like the tasks and
	 * decorators Unreal's behaviour tree editor lists). Registering the same name again replaces it.
	 */
	class NodeLibrary
	{
	public:
		void AddCondition(std::string name, ConditionFunction function, std::string description = {});
		void AddAction(std::string name, ActionFunction function, std::string description = {});

		/** Null when there is no such name. */
		const NodeFunction* FindCondition(const std::string& name) const;
		const NodeFunction* FindAction(const std::string& name) const;

		/** In the order they were registered. */
		const std::vector<NodeFunction>& GetConditions() const { return m_Conditions; }
		const std::vector<NodeFunction>& GetActions() const { return m_Actions; }

	private:
		std::vector<NodeFunction> m_Conditions;
		std::vector<NodeFunction> m_Actions;
	};
}
