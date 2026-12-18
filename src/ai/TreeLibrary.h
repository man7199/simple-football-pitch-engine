#pragma once

#include "ai/BehaviorTree.h"
#include "ai/NodeLibrary.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ge::ai
{
	struct TreeAsset;

	/**
	 * The game's behaviour trees by name, and the functions they can use (one per program, like the
	 * ComponentRegistry). The game registers its functions and its trees as written in code (the
	 * defaults); a tree saved from the editor (assets/ai/<name>.tree.json) replaces its default when
	 * the program starts, and the editor can swap a tree while the game runs.
	 *
	 * Swapping keeps the old tree alive (agents may still point at it until the game hands them the new
	 * one, and trees are small), and bumps GetVersion so the game knows to do that. Main thread only.
	 */
	class TreeLibrary
	{
	public:
		static TreeLibrary& Get();

		NodeLibrary& GetNodes() { return m_Nodes; }
		const NodeLibrary& GetNodes() const { return m_Nodes; }

		/** A tree as the game writes it in code; it is used until something replaces it. Same name: replaced. */
		void AddDefault(std::unique_ptr<BehaviorTree> tree);

		/** The tree in use under that name, or null. */
		const BehaviorTree* Find(const std::string& name) const;
		const BehaviorTree* FindDefault(const std::string& name) const;
		/** The names of the default trees, in the order they were added. */
		std::vector<std::string> GetNames() const;
		/** True while a tree loaded from a file or applied from the editor is used instead of the default. */
		bool IsReplaced(const std::string& name) const;

		/** Uses tree (named like a default) from now on. False for an unknown name. */
		bool Use(std::unique_ptr<BehaviorTree> tree);
		/** Back to the tree written in code. */
		void UseDefault(const std::string& name);
		/** Changes every time a tree in use changes. */
		uint32_t GetVersion() const { return m_Version; }

		// ---- Files ----
		/** Where tree files live (default "assets/ai", so exported games carry them). */
		void SetFolder(std::string folder) { m_Folder = std::move(folder); }
		const std::string& GetFolder() const { return m_Folder; }
		std::string GetFilePath(const std::string& name) const;
		bool HasFile(const std::string& name) const;
		/**
		 * For every default tree with a file: loads, checks and uses it. A broken file keeps the
		 * default and says why in problems. Returns how many were loaded.
		 */
		int LoadFiles(std::vector<std::string>& problems);
		bool LoadFile(const std::string& name, TreeAsset& asset, std::string& error) const;
		bool SaveFile(const TreeAsset& asset, std::string& error) const;
		/** Removes the file, so the next start uses the default again. */
		bool RemoveFile(const std::string& name, std::string& error) const;

	private:
		struct Entry
		{
			std::string Name;
			std::unique_ptr<BehaviorTree> Default;
			const BehaviorTree* Current = nullptr;
		};
		Entry* FindEntry(const std::string& name);
		const Entry* FindEntry(const std::string& name) const;

		NodeLibrary m_Nodes;
		std::vector<Entry> m_Entries;
		std::vector<std::unique_ptr<BehaviorTree>> m_Replacements;	// every tree ever used instead of a default
		std::string m_Folder = "assets/ai";
		uint32_t m_Version = 1;
	};
}
