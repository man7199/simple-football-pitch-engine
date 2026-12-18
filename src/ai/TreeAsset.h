#pragma once

#include "ai/BehaviorTree.h"
#include "core/JsonFwd.h"

#include <memory>
#include <string>
#include <vector>

namespace ge::ai
{
	class NodeLibrary;

	/** One node of a tree as data: what the editor changes and tree files hold. */
	struct TreeAssetNode
	{
		NodeKind Kind = NodeKind::Action;
		std::string Name;
		std::string Function;	// Condition, If, Action: a name in the NodeLibrary
		float Seconds = 0.f;	// Cooldown
		std::vector<TreeAssetNode> Children;
	};

	/**
	 * A behaviour tree as data. BehaviorTree is the fast, flat, shared form agents tick; this is the
	 * nested form that is easy to edit and to save, and BuildTree turns it into a BehaviorTree using the
	 * game's NodeLibrary (the logic stays in C++; the asset only names the functions).
	 *
	 * File (assets/ai/<name>.tree.json):
	 *   { "format": "behaviour-tree", "version": 1, "tree": "Opponent",
	 *     "root": { "kind": "Selector", "name": "Opponent", "children": [
	 *       { "kind": "If", "name": "Not defending?", "function": "IsNotDefending", "children": [ ... ] }, ... ] } }
	 */
	struct TreeAsset
	{
		std::string Name;
		TreeAssetNode Root;
	};

	/** Where a node is: child indices from the root (empty = the root). */
	using NodePath = std::vector<int>;

	/** A problem that stops the asset from building, and the node it is on. */
	struct TreeProblem
	{
		NodePath Path;
		std::string Message;
	};

	/** The asset of a built tree. Nodes built from a function directly (no name) get an empty Function. */
	TreeAsset MakeAsset(const BehaviorTree& tree);

	Json ToJson(const TreeAsset& asset);
	/** Fails (with a reason) when the text is not a tree file; problems inside the tree are Validate's. */
	bool FromJson(const Json& json, TreeAsset& asset, std::string& error);

	/** Everything that would stop BuildTree, in tree order. Empty when the asset is fine. */
	std::vector<TreeProblem> Validate(const TreeAsset& asset, const NodeLibrary& library);
	/** Null (and the first problem in error) when the asset does not validate. */
	std::unique_ptr<BehaviorTree> BuildTree(const TreeAsset& asset, const NodeLibrary& library, std::string& error);

	// ---- Editing (what the editor does; each returns false and changes nothing when it cannot) ----

	TreeAssetNode* FindNode(TreeAsset& asset, const NodePath& path);
	const TreeAssetNode* FindNode(const TreeAsset& asset, const NodePath& path);
	/** Appends node to the children of parent; added (optional) gets its path. */
	bool AddChild(TreeAsset& asset, const NodePath& parent, TreeAssetNode node, NodePath* added = nullptr);
	/** Removes the node and its subtree (not the root). */
	bool RemoveNode(TreeAsset& asset, const NodePath& path);
	/** Moves the node up (-1) or down (+1) among its siblings, which changes its priority; path follows it. */
	bool MoveNode(TreeAsset& asset, NodePath& path, int delta);
	/** Inserts a copy of the node right after it; path moves to the copy. */
	bool DuplicateNode(TreeAsset& asset, NodePath& path);
	/**
	 * Changes the node's kind when its children still fit: a leaf can't keep children, a decorator
	 * takes one. Switching between condition and action functions clears the function.
	 */
	bool ChangeKind(TreeAssetNode& node, NodeKind kind);
}
