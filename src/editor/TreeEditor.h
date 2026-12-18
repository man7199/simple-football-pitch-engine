#pragma once

#include "ai/TreeAsset.h"

#include <string>
#include <vector>

namespace ge
{
	/**
	 * Window > Behaviour tree editor: edits the game's behaviour trees (ai::TreeLibrary) as data.
	 *
	 * The conditions and actions are the game's C++ functions, registered by name; the editor only
	 * arranges them: which ones, in what order (a Selector's children are its priorities), under which
	 * Selector, Sequence, Parallel or decorator. The working copy is checked as you edit; Apply uses it
	 * at once (the bots start over on it, also while playing), Save also writes
	 * assets/ai/<tree>.tree.json, which replaces the tree written in code from the next start on.
	 */
	class TreeEditor
	{
	public:
		void Draw(bool* open);

	private:
		void SelectTree(const std::string& name);
		void LoadWorkingCopy();
		void DrawToolbar();
		void DrawOutline();
		void DrawNode(ai::TreeAssetNode& node, ai::NodePath& path, int priority);
		void DrawProperties();
		void DrawProblems(const std::vector<ai::TreeProblem>& problems);
		void DrawNodeMenu(const ai::NodePath& path);
		/** Call before every change: what Undo goes back to. */
		void BeginEdit();
		void Undo();
		void Apply(bool save);
		void SetStatus(std::string text, bool error);

		/**
		 * Changes to the tree's shape wait until the outline has been drawn: the outline walks the
		 * children it would change.
		 */
		enum class CommandType
		{
			None,
			AddChild,
			Duplicate,
			MoveUp,
			MoveDown,
			Remove
		};
		void Queue(CommandType type, const ai::NodePath& path, ai::NodeKind kind = ai::NodeKind::Action);
		void RunCommand();

		std::string m_TreeName;
		ai::TreeAsset m_Asset;		// the working copy
		bool m_Dirty = false;		// changed since it was last applied or loaded
		ai::NodePath m_Selected;
		std::vector<ai::TreeAsset> m_UndoStack;
		std::string m_Status;
		bool m_StatusError = false;
		CommandType m_Command = CommandType::None;
		ai::NodePath m_CommandPath;
		ai::NodeKind m_CommandKind = ai::NodeKind::Action;
	};
}
