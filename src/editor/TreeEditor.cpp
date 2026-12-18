#include "editor/TreeEditor.h"

#include "ai/NodeLibrary.h"
#include "ai/TreeLibrary.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>

namespace ge
{
	namespace
	{
		constexpr size_t kUndoLimit = 64;

		const ai::NodeKind kAllKinds[] = {
			ai::NodeKind::Selector, ai::NodeKind::Sequence, ai::NodeKind::Parallel,
			ai::NodeKind::If, ai::NodeKind::Inverter, ai::NodeKind::Succeeder, ai::NodeKind::Cooldown,
			ai::NodeKind::Condition, ai::NodeKind::Action,
		};

		const char* DescribeKind(ai::NodeKind kind)
		{
			switch (kind)
			{
			case ai::NodeKind::Selector: return "Tries its children top to bottom; the first that does not fail wins (a priority list).";
			case ai::NodeKind::Sequence: return "Runs its children in order; stops at the first that does not succeed.";
			case ai::NodeKind::Parallel: return "Ticks every child each think; its result is the first child's.";
			case ai::NodeKind::If: return "Runs its one child only while a condition holds.";
			case ai::NodeKind::Inverter: return "Turns its child's Success into Failure and back.";
			case ai::NodeKind::Succeeder: return "Turns its child's Failure into Success.";
			case ai::NodeKind::Cooldown: return "After its child finishes, fails for a number of seconds.";
			case ai::NodeKind::Condition: return "A yes/no question: one of the game's conditions.";
			case ai::NodeKind::Action: return "Does something, maybe over several frames: one of the game's actions.";
			}
			return "";
		}

		ImVec4 KindColor(ai::NodeKind kind)
		{
			if (kind == ai::NodeKind::Condition || kind == ai::NodeKind::If)
			{
				return ImVec4(0.55f, 0.75f, 1.f, 1.f);	// conditions: blue
			}
			if (kind == ai::NodeKind::Action)
			{
				return ImVec4(1.f, 0.72f, 0.42f, 1.f);	// actions: orange
			}
			return ImGui::GetStyleColorVec4(ImGuiCol_Text);
		}

		/** "New sequence" for a new node of that kind. */
		std::string NewName(ai::NodeKind kind)
		{
			std::string name = ai::ToString(kind);
			for (char& c : name)
			{
				c = (char)((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
			}
			return "New " + name;
		}

		bool StartsWith(const ai::NodePath& path, const ai::NodePath& prefix)
		{
			return path.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), path.begin());
		}
	}

	void TreeEditor::SetStatus(std::string text, bool error)
	{
		m_Status = std::move(text);
		m_StatusError = error;
	}

	void TreeEditor::SelectTree(const std::string& name)
	{
		m_TreeName = name;
		LoadWorkingCopy();
		m_UndoStack.clear();
		m_Selected.clear();
		SetStatus("", false);
	}

	void TreeEditor::LoadWorkingCopy()
	{
		const ai::BehaviorTree* tree = ai::TreeLibrary::Get().Find(m_TreeName);
		m_Asset = tree != nullptr ? ai::MakeAsset(*tree) : ai::TreeAsset();
		m_Asset.Name = m_TreeName;
		m_Dirty = false;
		if (ai::FindNode(m_Asset, m_Selected) == nullptr)
		{
			m_Selected.clear();
		}
	}

	void TreeEditor::BeginEdit()
	{
		m_UndoStack.push_back(m_Asset);
		if (m_UndoStack.size() > kUndoLimit)
		{
			m_UndoStack.erase(m_UndoStack.begin());
		}
		m_Dirty = true;
	}

	void TreeEditor::Undo()
	{
		if (m_UndoStack.empty())
		{
			return;
		}
		m_Asset = std::move(m_UndoStack.back());
		m_UndoStack.pop_back();
		m_Dirty = true;
		if (ai::FindNode(m_Asset, m_Selected) == nullptr)
		{
			m_Selected.clear();
		}
	}

	void TreeEditor::Apply(bool save)
	{
		ai::TreeLibrary& library = ai::TreeLibrary::Get();
		std::string error;
		std::unique_ptr<ai::BehaviorTree> tree = ai::BuildTree(m_Asset, library.GetNodes(), error);
		if (tree == nullptr)
		{
			SetStatus("Not applied: " + error, true);
			return;
		}
		if (save && !library.SaveFile(m_Asset, error))
		{
			SetStatus("Not saved: " + error, true);
			return;
		}
		library.Use(std::move(tree));
		m_Dirty = false;
		if (save)
		{
			SetStatus("Saved to " + library.GetFilePath(m_TreeName) + " and in use (also from the next start).", false);
		}
		else
		{
			SetStatus("In use. Not saved: the next start uses " + std::string(library.HasFile(m_TreeName) ? "the saved file" : "the tree written in code") + " again.", false);
		}
	}

	void TreeEditor::Queue(CommandType type, const ai::NodePath& path, ai::NodeKind kind)
	{
		m_Command = type;
		m_CommandPath = path;
		m_CommandKind = kind;
	}

	void TreeEditor::RunCommand()
	{
		const CommandType type = m_Command;
		m_Command = CommandType::None;
		if (type == CommandType::None)
		{
			return;
		}
		ai::TreeAsset before = m_Asset;
		ai::NodePath path = m_CommandPath;
		bool done = false;
		switch (type)
		{
		case CommandType::AddChild:
		{
			ai::TreeAssetNode node;
			node.Kind = m_CommandKind;
			node.Name = NewName(m_CommandKind);
			node.Seconds = m_CommandKind == ai::NodeKind::Cooldown ? 1.f : 0.f;
			ai::NodePath added;
			done = ai::AddChild(m_Asset, path, std::move(node), &added);
			if (done)
			{
				m_Selected = added;
			}
			break;
		}
		case CommandType::Duplicate:
			done = ai::DuplicateNode(m_Asset, path);
			if (done)
			{
				m_Selected = path;
			}
			break;
		case CommandType::MoveUp:
		case CommandType::MoveDown:
			done = ai::MoveNode(m_Asset, path, type == CommandType::MoveUp ? -1 : 1);
			if (done)
			{
				m_Selected = path;
			}
			break;
		case CommandType::Remove:
			done = ai::RemoveNode(m_Asset, path);
			if (done && StartsWith(m_Selected, m_CommandPath))
			{
				m_Selected.assign(m_CommandPath.begin(), m_CommandPath.end() - 1);	// its parent
			}
			break;
		case CommandType::None:
			break;
		}
		if (done)
		{
			m_UndoStack.push_back(std::move(before));
			if (m_UndoStack.size() > kUndoLimit)
			{
				m_UndoStack.erase(m_UndoStack.begin());
			}
			m_Dirty = true;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Drawing
	// ---------------------------------------------------------------------------------------------

	void TreeEditor::Draw(bool* open)
	{
		ImGui::SetNextWindowSize(ImVec2(820.f, 640.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin("Behaviour tree editor", open))
		{
			ImGui::End();
			return;
		}
		ai::TreeLibrary& library = ai::TreeLibrary::Get();
		const std::vector<std::string> names = library.GetNames();
		if (names.empty())
		{
			ImGui::TextWrapped("The game has registered no behaviour trees.");
			ImGui::End();
			return;
		}
		if (m_TreeName.empty() || library.Find(m_TreeName) == nullptr)
		{
			SelectTree(names.front());
		}

		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput
			&& ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false))
		{
			Undo();
		}

		DrawToolbar();
		const std::vector<ai::TreeProblem> problems = ai::Validate(m_Asset, library.GetNodes());
		DrawProblems(problems);

		if (ImGui::BeginTable("##tree", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, ImVec2(0.f, 0.f)))
		{
			ImGui::TableSetupColumn("Tree", ImGuiTableColumnFlags_WidthStretch, 0.58f);
			ImGui::TableSetupColumn("Node", ImGuiTableColumnFlags_WidthStretch, 0.42f);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			DrawOutline();
			ImGui::TableSetColumnIndex(1);
			DrawProperties();
			ImGui::EndTable();
		}
		RunCommand();
		ImGui::End();
	}

	void TreeEditor::DrawToolbar()
	{
		ai::TreeLibrary& library = ai::TreeLibrary::Get();

		ImGui::SetNextItemWidth(180.f);
		ImGui::BeginDisabled(m_Dirty);
		if (ImGui::BeginCombo("Tree", m_TreeName.c_str()))
		{
			for (const std::string& name : library.GetNames())
			{
				if (ImGui::Selectable(name.c_str(), name == m_TreeName) && name != m_TreeName)
				{
					SelectTree(name);
				}
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		if (m_Dirty)
		{
			ImGui::SetItemTooltip("Apply, Save or Revert the changes first.");
		}
		ImGui::SameLine();
		const bool replaced = library.IsReplaced(m_TreeName);
		const bool hasFile = library.HasFile(m_TreeName);
		ImGui::TextDisabled("In use: %s%s%s", replaced ? "edited tree" : "tree written in code", hasFile ? "  |  saved file: " : "",
			hasFile ? library.GetFilePath(m_TreeName).c_str() : "");

		const bool valid = ai::Validate(m_Asset, library.GetNodes()).empty();
		ImGui::BeginDisabled(!valid || !m_Dirty);
		if (ImGui::Button("Apply"))
		{
			Apply(false);
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Use this tree now. While playing, every bot starts over on it.\nNot written to disk: the next start uses the saved file or the code again.");
		ImGui::SameLine();
		ImGui::BeginDisabled(!valid);
		if (ImGui::Button("Save"))
		{
			Apply(true);
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Use it now and write it to %s:\nit replaces the tree written in code from now on (exported games too).", library.GetFilePath(m_TreeName).c_str());
		ImGui::SameLine();
		ImGui::BeginDisabled(!m_Dirty);
		if (ImGui::Button("Revert"))
		{
			BeginEdit();
			LoadWorkingCopy();
			SetStatus("Back to the tree in use.", false);
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Drop the changes: back to the tree in use.");
		ImGui::SameLine();
		ImGui::BeginDisabled(m_UndoStack.empty());
		if (ImGui::Button("Undo"))
		{
			Undo();
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Ctrl+Z");
		ImGui::SameLine();
		ImGui::TextDisabled("|");
		ImGui::SameLine();
		if (ImGui::Button("Load code tree"))
		{
			if (const ai::BehaviorTree* tree = library.FindDefault(m_TreeName))
			{
				BeginEdit();
				m_Asset = ai::MakeAsset(*tree);
				SetStatus("The tree as written in code. Apply or Save to use it.", false);
			}
		}
		ImGui::SetItemTooltip("Put the tree as written in C++ into the editor (to start again from it).");
		ImGui::SameLine();
		ImGui::BeginDisabled(!hasFile);
		if (ImGui::Button("Delete saved file"))
		{
			std::string error;
			if (library.RemoveFile(m_TreeName, error))
			{
				library.UseDefault(m_TreeName);
				LoadWorkingCopy();
				m_UndoStack.clear();
				SetStatus("File deleted: the tree written in code is in use again.", false);
			}
			else
			{
				SetStatus(error, true);
			}
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Remove %s and go back to the tree written in code.", library.GetFilePath(m_TreeName).c_str());

		if (!m_Status.empty())
		{
			if (m_StatusError)
			{
				ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", m_Status.c_str());
			}
			else
			{
				ImGui::TextDisabled("%s", m_Status.c_str());
			}
		}
		if (m_Dirty)
		{
			ImGui::TextColored(ImVec4(1.f, 0.8f, 0.3f, 1.f), "Changed (not applied)");
		}
		ImGui::Separator();
	}

	void TreeEditor::DrawProblems(const std::vector<ai::TreeProblem>& problems)
	{
		if (problems.empty())
		{
			return;
		}
		ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%d problem%s (click to select the node):", (int)problems.size(), problems.size() == 1 ? "" : "s");
		for (size_t i = 0; i < problems.size() && i < 6; ++i)
		{
			ImGui::PushID((int)i);
			if (ImGui::Selectable(problems[i].Message.c_str(), false))
			{
				m_Selected = problems[i].Path;
			}
			ImGui::PopID();
		}
		ImGui::Separator();
	}

	void TreeEditor::DrawOutline()
	{
		ImGui::BeginChild("##outline", ImVec2(0.f, 0.f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
		ImGui::TextDisabled("Children run top to bottom: in a Selector, higher = tried first. Right-click a node for more.");
		ai::NodePath path;
		DrawNode(m_Asset.Root, path, 0);
		ImGui::EndChild();
	}

	void TreeEditor::DrawNode(ai::TreeAssetNode& node, ai::NodePath& path, int priority)
	{
		const ai::NodeLibrary& nodes = ai::TreeLibrary::Get().GetNodes();
		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick
			| ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
		if (node.Children.empty())
		{
			flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
		}
		if (path == m_Selected)
		{
			flags |= ImGuiTreeNodeFlags_Selected;
		}

		char label[320];
		if (priority > 0)
		{
			std::snprintf(label, sizeof(label), "#%d  %s  %s", priority, ai::ToString(node.Kind), node.Name.c_str());
		}
		else
		{
			std::snprintf(label, sizeof(label), "%s  %s", ai::ToString(node.Kind), node.Name.c_str());
		}
		ImGui::PushStyleColor(ImGuiCol_Text, KindColor(node.Kind));
		const bool open = ImGui::TreeNodeEx("node", flags, "%s", label);	// id: the PushID path around it
		ImGui::PopStyleColor();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
		{
			m_Selected = path;
		}
		if (ImGui::BeginPopupContextItem())
		{
			m_Selected = path;
			DrawNodeMenu(path);
			ImGui::EndPopup();
		}

		// The function after the name, and a mark on nodes with a problem.
		const bool usesFunction = ai::UsesCondition(node.Kind) || ai::UsesAction(node.Kind);
		if (usesFunction)
		{
			const bool known = ai::UsesCondition(node.Kind) ? nodes.FindCondition(node.Function) != nullptr : nodes.FindAction(node.Function) != nullptr;
			ImGui::SameLine();
			if (known)
			{
				ImGui::TextDisabled("%s()", node.Function.c_str());
			}
			else
			{
				ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", node.Function.empty() ? "(pick a function)" : (node.Function + "?").c_str());
			}
		}
		if (node.Kind == ai::NodeKind::Cooldown)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("%.2f s", node.Seconds);
		}

		if (open && !node.Children.empty())
		{
			const bool numbered = node.Kind == ai::NodeKind::Selector;
			for (size_t i = 0; i < node.Children.size(); ++i)
			{
				path.push_back((int)i);
				ImGui::PushID((int)i);
				DrawNode(node.Children[i], path, numbered ? (int)i + 1 : 0);
				ImGui::PopID();
				path.pop_back();
			}
			ImGui::TreePop();
		}
	}

	void TreeEditor::DrawNodeMenu(const ai::NodePath& path)
	{
		const ai::TreeAssetNode* node = ai::FindNode(m_Asset, path);
		if (node == nullptr)
		{
			return;
		}
		const bool takesChild = !ai::IsLeaf(node->Kind) && !(ai::IsDecorator(node->Kind) && !node->Children.empty());
		if (ImGui::BeginMenu("Add child", takesChild))
		{
			for (const ai::NodeKind kind : kAllKinds)
			{
				if (ImGui::MenuItem(ai::ToString(kind)))
				{
					Queue(CommandType::AddChild, path, kind);
				}
				ImGui::SetItemTooltip("%s", DescribeKind(kind));
			}
			ImGui::EndMenu();
		}
		const bool isRoot = path.empty();
		if (ImGui::MenuItem("Duplicate", nullptr, false, !isRoot))
		{
			Queue(CommandType::Duplicate, path);
		}
		if (ImGui::MenuItem("Move up (higher priority)", nullptr, false, !isRoot && path.back() > 0))
		{
			Queue(CommandType::MoveUp, path);
		}
		if (ImGui::MenuItem("Move down (lower priority)", nullptr, false, !isRoot))
		{
			Queue(CommandType::MoveDown, path);
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Delete (with its children)", nullptr, false, !isRoot))
		{
			Queue(CommandType::Remove, path);
		}
	}

	void TreeEditor::DrawProperties()
	{
		ImGui::BeginChild("##node", ImVec2(0.f, 0.f));
		ai::TreeAssetNode* node = ai::FindNode(m_Asset, m_Selected);
		if (node == nullptr)
		{
			ImGui::TextDisabled("Select a node in the tree.");
			ImGui::EndChild();
			return;
		}
		const ai::NodeLibrary& nodes = ai::TreeLibrary::Get().GetNodes();

		// Kind: only the ones its children still fit.
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##kind", ai::ToString(node->Kind)))
		{
			for (const ai::NodeKind kind : kAllKinds)
			{
				ai::TreeAssetNode test = *node;
				const bool fits = ai::ChangeKind(test, kind);
				ImGui::BeginDisabled(!fits);
				if (ImGui::Selectable(ai::ToString(kind), kind == node->Kind) && kind != node->Kind && fits)
				{
					BeginEdit();
					node = ai::FindNode(m_Asset, m_Selected);
					ai::ChangeKind(*node, kind);
				}
				ImGui::EndDisabled();
				ImGui::SetItemTooltip("%s%s", DescribeKind(kind), fits ? "" : "\n(Its children don't fit this kind.)");
			}
			ImGui::EndCombo();
		}
		ImGui::TextWrapped("%s", DescribeKind(node->Kind));
		ImGui::Spacing();

		// Name: what the AI debugger and the trees' pictures show.
		char name[256];
		std::snprintf(name, sizeof(name), "%s", node->Name.c_str());
		ImGui::TextUnformatted("Name");
		ImGui::SetNextItemWidth(-FLT_MIN);
		const bool nameChanged = ImGui::InputText("##name", name, sizeof(name));
		if (ImGui::IsItemActivated())
		{
			BeginEdit();
			node = ai::FindNode(m_Asset, m_Selected);
		}
		if (nameChanged)
		{
			node->Name = name;
			m_Dirty = true;
		}

		// Function: the game's C++ condition or action this node calls.
		if (ai::UsesCondition(node->Kind) || ai::UsesAction(node->Kind))
		{
			const bool condition = ai::UsesCondition(node->Kind);
			const std::vector<ai::NodeFunction>& list = condition ? nodes.GetConditions() : nodes.GetActions();
			const ai::NodeFunction* current = condition ? nodes.FindCondition(node->Function) : nodes.FindAction(node->Function);
			ImGui::Spacing();
			ImGui::TextUnformatted(condition ? "Condition" : "Action");
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##function", current != nullptr ? current->Name.c_str() : "(pick one)", ImGuiComboFlags_HeightLarge))
			{
				for (const ai::NodeFunction& function : list)
				{
					if (ImGui::Selectable(function.Name.c_str(), current == &function) && current != &function)
					{
						BeginEdit();
						node = ai::FindNode(m_Asset, m_Selected);
						node->Function = function.Name;
					}
					ImGui::SetItemTooltip("%s", function.Description.c_str());
				}
				ImGui::EndCombo();
			}
			if (current != nullptr && !current->Description.empty())
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
				ImGui::TextWrapped("%s", current->Description.c_str());
				ImGui::PopStyleColor();
			}
		}

		if (node->Kind == ai::NodeKind::Cooldown)
		{
			ImGui::Spacing();
			ImGui::TextUnformatted("Seconds");
			ImGui::SetNextItemWidth(-FLT_MIN);
			float seconds = node->Seconds;
			const bool changed = ImGui::DragFloat("##seconds", &seconds, 0.05f, 0.f, 600.f, "%.2f s");
			if (ImGui::IsItemActivated())
			{
				BeginEdit();
				node = ai::FindNode(m_Asset, m_Selected);
			}
			if (changed)
			{
				node->Seconds = seconds < 0.f ? 0.f : seconds;
				m_Dirty = true;
			}
		}

		// The same as the right-click menu.
		ImGui::Spacing();
		ImGui::Separator();
		const ai::NodePath path = m_Selected;
		const bool isRoot = path.empty();
		const bool takesChild = !ai::IsLeaf(node->Kind) && !(ai::IsDecorator(node->Kind) && !node->Children.empty());
		ImGui::BeginDisabled(!takesChild);
		if (ImGui::Button("Add child..."))
		{
			ImGui::OpenPopup("##addchild");
		}
		ImGui::EndDisabled();
		if (ImGui::BeginPopup("##addchild"))
		{
			for (const ai::NodeKind kind : kAllKinds)
			{
				if (ImGui::MenuItem(ai::ToString(kind)))
				{
					Queue(CommandType::AddChild, path, kind);
				}
				ImGui::SetItemTooltip("%s", DescribeKind(kind));
			}
			ImGui::EndPopup();
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(isRoot);
		if (ImGui::Button("Duplicate"))
		{
			Queue(CommandType::Duplicate, path);
		}
		ImGui::SameLine();
		if (ImGui::ArrowButton("##up", ImGuiDir_Up))
		{
			Queue(CommandType::MoveUp, path);
		}
		ImGui::SetItemTooltip("Move up: tried earlier (higher priority) in a Selector.");
		ImGui::SameLine();
		if (ImGui::ArrowButton("##down", ImGuiDir_Down))
		{
			Queue(CommandType::MoveDown, path);
		}
		ImGui::SetItemTooltip("Move down: tried later (lower priority) in a Selector.");
		ImGui::SameLine();
		if (ImGui::Button("Delete"))
		{
			Queue(CommandType::Remove, path);
		}
		ImGui::EndDisabled();
		ImGui::EndChild();
	}
}
