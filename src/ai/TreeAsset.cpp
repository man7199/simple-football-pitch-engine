#include "ai/TreeAsset.h"

#include "ai/NodeLibrary.h"
#include "core/Json.h"

namespace ge::ai
{
	namespace
	{
		constexpr const char* kFormat = "behaviour-tree";
		constexpr int kVersion = 1;

		TreeAssetNode MakeNode(const BehaviorTree& tree, uint16_t index)
		{
			const Node& source = tree.GetNodes()[index];
			TreeAssetNode node;
			node.Kind = source.Kind;
			node.Name = source.Name;
			node.Function = source.Function;
			node.Seconds = source.Seconds;
			for (const uint16_t child : source.Children)
			{
				node.Children.push_back(MakeNode(tree, child));
			}
			return node;
		}

		Json NodeToJson(const TreeAssetNode& node)
		{
			Json json = Json::object();
			json["kind"] = ToString(node.Kind);
			json["name"] = node.Name;
			if (UsesCondition(node.Kind) || UsesAction(node.Kind))
			{
				json["function"] = node.Function;
			}
			if (node.Kind == NodeKind::Cooldown)
			{
				json["seconds"] = node.Seconds;
			}
			if (!node.Children.empty())
			{
				Json children = Json::array();
				for (const TreeAssetNode& child : node.Children)
				{
					children.push_back(NodeToJson(child));
				}
				json["children"] = std::move(children);
			}
			return json;
		}

		bool NodeFromJson(const Json& json, TreeAssetNode& node, const std::string& where, std::string& error, int depth)
		{
			if (depth > 64)
			{
				error = where + ": nested too deep";
				return false;
			}
			if (!json.is_object())
			{
				error = where + ": a node must be an object";
				return false;
			}
			const std::string& kind = JsonString(JsonGet(json, "kind"));
			if (!ParseNodeKind(kind, node.Kind))
			{
				error = where + ": unknown kind \"" + kind + "\"";
				return false;
			}
			node.Name = JsonString(JsonGet(json, "name"));
			node.Function = JsonString(JsonGet(json, "function"));
			node.Seconds = JsonFloat(JsonGet(json, "seconds"), 0.f);
			const Json& children = JsonGet(json, "children");
			if (!children.is_null() && !children.is_array())
			{
				error = where + ": children must be an array";
				return false;
			}
			for (const Json& child : JsonItems(children))
			{
				TreeAssetNode childNode;
				const std::string childWhere = where + " > " + (child.is_object() ? JsonString(JsonGet(child, "name")) : std::string("?"));
				if (!NodeFromJson(child, childNode, childWhere, error, depth + 1))
				{
					return false;
				}
				node.Children.push_back(std::move(childNode));
			}
			return true;
		}

		std::string Describe(const TreeAssetNode& node)
		{
			return "\"" + (node.Name.empty() ? std::string(ToString(node.Kind)) : node.Name) + "\"";
		}

		void ValidateNode(const TreeAssetNode& node, NodePath& path, const NodeLibrary& library, std::vector<TreeProblem>& problems)
		{
			const auto problem = [&](std::string message) { problems.push_back({ path, Describe(node) + ": " + std::move(message) }); };
			if (IsComposite(node.Kind) && node.Children.empty())
			{
				problem(std::string(ToString(node.Kind)) + " needs at least one child");
			}
			if (IsDecorator(node.Kind) && node.Children.size() != 1)
			{
				problem(std::string(ToString(node.Kind)) + " needs exactly one child");
			}
			if (IsLeaf(node.Kind) && !node.Children.empty())
			{
				problem(std::string(ToString(node.Kind)) + " can't have children");
			}
			if (UsesCondition(node.Kind) && library.FindCondition(node.Function) == nullptr)
			{
				problem(node.Function.empty() ? "pick a condition" : "no condition called " + node.Function);
			}
			if (UsesAction(node.Kind) && library.FindAction(node.Function) == nullptr)
			{
				problem(node.Function.empty() ? "pick an action" : "no action called " + node.Function);
			}
			if (node.Kind == NodeKind::Cooldown && !(node.Seconds >= 0.f))
			{
				problem("seconds can't be negative");
			}
			for (size_t i = 0; i < node.Children.size(); ++i)
			{
				path.push_back((int)i);
				ValidateNode(node.Children[i], path, library, problems);
				path.pop_back();
			}
		}

		size_t CountNodes(const TreeAssetNode& node)
		{
			size_t count = 1;
			for (const TreeAssetNode& child : node.Children)
			{
				count += CountNodes(child);
			}
			return count;
		}

		void BuildNode(const TreeAssetNode& node, TreeBuilder& builder)
		{
			switch (node.Kind)
			{
			case NodeKind::Selector: builder.Selector(node.Name); break;
			case NodeKind::Sequence: builder.Sequence(node.Name); break;
			case NodeKind::Parallel: builder.Parallel(node.Name); break;
			case NodeKind::If: builder.If(node.Name, node.Function.c_str()); break;
			case NodeKind::Inverter: builder.Inverter(node.Name); break;
			case NodeKind::Succeeder: builder.Succeeder(node.Name); break;
			case NodeKind::Cooldown: builder.Cooldown(node.Name, node.Seconds); break;
			case NodeKind::Condition: builder.Condition(node.Name, node.Function.c_str()); return;
			case NodeKind::Action: builder.Action(node.Name, node.Function.c_str()); return;
			}
			for (const TreeAssetNode& child : node.Children)
			{
				BuildNode(child, builder);
			}
			builder.End();
		}

		/** The node's parent and its index there; false for the root or a path that leads nowhere. */
		bool FindParent(TreeAsset& asset, const NodePath& path, TreeAssetNode*& parent, size_t& index)
		{
			if (path.empty())
			{
				return false;
			}
			const NodePath parentPath(path.begin(), path.end() - 1);
			parent = FindNode(asset, parentPath);
			index = (size_t)path.back();
			return parent != nullptr && path.back() >= 0 && index < parent->Children.size();
		}
	}

	TreeAsset MakeAsset(const BehaviorTree& tree)
	{
		TreeAsset asset;
		asset.Name = tree.GetName();
		if (!tree.GetNodes().empty())
		{
			asset.Root = MakeNode(tree, 0);
		}
		return asset;
	}

	Json ToJson(const TreeAsset& asset)
	{
		Json json = Json::object();
		json["format"] = kFormat;
		json["version"] = kVersion;
		json["tree"] = asset.Name;
		json["root"] = NodeToJson(asset.Root);
		return json;
	}

	bool FromJson(const Json& json, TreeAsset& asset, std::string& error)
	{
		if (!json.is_object() || JsonString(JsonGet(json, "format")) != kFormat)
		{
			error = "not a behaviour tree file (\"format\" should be \"" + std::string(kFormat) + "\")";
			return false;
		}
		const int version = JsonInt(JsonGet(json, "version"), 0);
		if (version < 1 || version > kVersion)
		{
			error = "unsupported version " + std::to_string(version);
			return false;
		}
		TreeAsset loaded;
		loaded.Name = JsonString(JsonGet(json, "tree"));
		if (!NodeFromJson(JsonGet(json, "root"), loaded.Root, "root", error, 0))
		{
			return false;
		}
		asset = std::move(loaded);
		return true;
	}

	std::vector<TreeProblem> Validate(const TreeAsset& asset, const NodeLibrary& library)
	{
		std::vector<TreeProblem> problems;
		NodePath path;
		ValidateNode(asset.Root, path, library, problems);
		if (CountNodes(asset.Root) >= 0xFFFF)
		{
			problems.push_back({ {}, "too many nodes" });
		}
		return problems;
	}

	std::unique_ptr<BehaviorTree> BuildTree(const TreeAsset& asset, const NodeLibrary& library, std::string& error)
	{
		const std::vector<TreeProblem> problems = Validate(asset, library);
		if (!problems.empty())
		{
			error = problems.front().Message;
			return nullptr;
		}
		TreeBuilder builder(asset.Name, &library);
		BuildNode(asset.Root, builder);
		std::unique_ptr<BehaviorTree> tree = builder.Build();
		if (tree == nullptr)
		{
			error = builder.GetError();
		}
		return tree;
	}

	TreeAssetNode* FindNode(TreeAsset& asset, const NodePath& path)
	{
		TreeAssetNode* node = &asset.Root;
		for (const int index : path)
		{
			if (index < 0 || (size_t)index >= node->Children.size())
			{
				return nullptr;
			}
			node = &node->Children[(size_t)index];
		}
		return node;
	}

	const TreeAssetNode* FindNode(const TreeAsset& asset, const NodePath& path)
	{
		return FindNode(const_cast<TreeAsset&>(asset), path);
	}

	bool AddChild(TreeAsset& asset, const NodePath& parent, TreeAssetNode node, NodePath* added)
	{
		TreeAssetNode* target = FindNode(asset, parent);
		if (target == nullptr || IsLeaf(target->Kind) || (IsDecorator(target->Kind) && !target->Children.empty()))
		{
			return false;
		}
		target->Children.push_back(std::move(node));
		if (added != nullptr)
		{
			*added = parent;
			added->push_back((int)target->Children.size() - 1);
		}
		return true;
	}

	bool RemoveNode(TreeAsset& asset, const NodePath& path)
	{
		TreeAssetNode* parent = nullptr;
		size_t index = 0;
		if (!FindParent(asset, path, parent, index))
		{
			return false;
		}
		parent->Children.erase(parent->Children.begin() + (std::ptrdiff_t)index);
		return true;
	}

	bool MoveNode(TreeAsset& asset, NodePath& path, int delta)
	{
		TreeAssetNode* parent = nullptr;
		size_t index = 0;
		if (!FindParent(asset, path, parent, index))
		{
			return false;
		}
		const long long target = (long long)index + delta;
		if (target < 0 || target >= (long long)parent->Children.size())
		{
			return false;
		}
		std::swap(parent->Children[index], parent->Children[(size_t)target]);
		path.back() = (int)target;
		return true;
	}

	bool DuplicateNode(TreeAsset& asset, NodePath& path)
	{
		TreeAssetNode* parent = nullptr;
		size_t index = 0;
		if (!FindParent(asset, path, parent, index) || IsDecorator(parent->Kind))
		{
			return false;	// the root has no siblings; a decorator takes one child
		}
		TreeAssetNode copy = parent->Children[index];
		parent->Children.insert(parent->Children.begin() + (std::ptrdiff_t)index + 1, std::move(copy));
		path.back() = (int)index + 1;
		return true;
	}

	bool ChangeKind(TreeAssetNode& node, NodeKind kind)
	{
		if ((IsLeaf(kind) && !node.Children.empty()) || (IsDecorator(kind) && node.Children.size() > 1))
		{
			return false;
		}
		const bool conditionBefore = UsesCondition(node.Kind);
		const bool actionBefore = UsesAction(node.Kind);
		node.Kind = kind;
		if ((conditionBefore && !UsesCondition(kind)) || (actionBefore && !UsesAction(kind)) || (!conditionBefore && !actionBefore))
		{
			node.Function.clear();
		}
		return true;
	}
}
