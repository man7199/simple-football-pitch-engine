#include "ai/TreeLibrary.h"

#include "ai/TreeAsset.h"
#include "core/Json.h"

#include <filesystem>

namespace ge::ai
{
	TreeLibrary& TreeLibrary::Get()
	{
		static TreeLibrary library;
		return library;
	}

	TreeLibrary::Entry* TreeLibrary::FindEntry(const std::string& name)
	{
		for (Entry& entry : m_Entries)
		{
			if (entry.Name == name)
			{
				return &entry;
			}
		}
		return nullptr;
	}

	const TreeLibrary::Entry* TreeLibrary::FindEntry(const std::string& name) const
	{
		return const_cast<TreeLibrary*>(this)->FindEntry(name);
	}

	void TreeLibrary::AddDefault(std::unique_ptr<BehaviorTree> tree)
	{
		if (tree == nullptr)
		{
			return;
		}
		Entry* entry = FindEntry(tree->GetName());
		if (entry == nullptr)
		{
			m_Entries.push_back(Entry());
			entry = &m_Entries.back();
			entry->Name = tree->GetName();
		}
		const bool wasDefault = entry->Current == nullptr || entry->Current == entry->Default.get();
		entry->Default = std::move(tree);
		if (wasDefault)
		{
			entry->Current = entry->Default.get();
		}
		++m_Version;
	}

	const BehaviorTree* TreeLibrary::Find(const std::string& name) const
	{
		const Entry* entry = FindEntry(name);
		return entry != nullptr ? entry->Current : nullptr;
	}

	const BehaviorTree* TreeLibrary::FindDefault(const std::string& name) const
	{
		const Entry* entry = FindEntry(name);
		return entry != nullptr ? entry->Default.get() : nullptr;
	}

	std::vector<std::string> TreeLibrary::GetNames() const
	{
		std::vector<std::string> names;
		for (const Entry& entry : m_Entries)
		{
			names.push_back(entry.Name);
		}
		return names;
	}

	bool TreeLibrary::IsReplaced(const std::string& name) const
	{
		const Entry* entry = FindEntry(name);
		return entry != nullptr && entry->Current != entry->Default.get();
	}

	bool TreeLibrary::Use(std::unique_ptr<BehaviorTree> tree)
	{
		Entry* entry = tree != nullptr ? FindEntry(tree->GetName()) : nullptr;
		if (entry == nullptr)
		{
			return false;
		}
		entry->Current = tree.get();
		m_Replacements.push_back(std::move(tree));
		++m_Version;
		return true;
	}

	void TreeLibrary::UseDefault(const std::string& name)
	{
		Entry* entry = FindEntry(name);
		if (entry != nullptr && entry->Current != entry->Default.get())
		{
			entry->Current = entry->Default.get();
			++m_Version;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Files
	// ---------------------------------------------------------------------------------------------

	std::string TreeLibrary::GetFilePath(const std::string& name) const
	{
		// Letters, digits, '-' and '_' only, so any tree name makes a safe file name.
		std::string file;
		for (const char c : name)
		{
			const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
			file += keep ? c : '_';
		}
		return m_Folder + "/" + (file.empty() ? std::string("tree") : file) + ".tree.json";
	}

	bool TreeLibrary::HasFile(const std::string& name) const
	{
		std::error_code error;
		return std::filesystem::exists(GetFilePath(name), error);
	}

	bool TreeLibrary::LoadFile(const std::string& name, TreeAsset& asset, std::string& error) const
	{
		Json json;
		if (!LoadJsonFile(GetFilePath(name), json, error))
		{
			return false;
		}
		if (!FromJson(json, asset, error))
		{
			error = GetFilePath(name) + ": " + error;
			return false;
		}
		if (asset.Name != name)
		{
			error = GetFilePath(name) + ": the file is for tree \"" + asset.Name + "\", not \"" + name + "\"";
			return false;
		}
		return true;
	}

	int TreeLibrary::LoadFiles(std::vector<std::string>& problems)
	{
		int loaded = 0;
		for (const std::string& name : GetNames())
		{
			if (!HasFile(name))
			{
				continue;
			}
			TreeAsset asset;
			std::string error;
			std::unique_ptr<BehaviorTree> tree;
			if (LoadFile(name, asset, error))
			{
				tree = BuildTree(asset, m_Nodes, error);
				if (tree == nullptr)
				{
					error = GetFilePath(name) + ": " + error;
				}
			}
			if (tree == nullptr)
			{
				problems.push_back(error + " (using the tree written in code)");
				continue;
			}
			Use(std::move(tree));
			++loaded;
		}
		return loaded;
	}

	bool TreeLibrary::SaveFile(const TreeAsset& asset, std::string& error) const
	{
		if (FindEntry(asset.Name) == nullptr)
		{
			error = "no tree called \"" + asset.Name + "\"";
			return false;
		}
		if (!SaveJsonFile(GetFilePath(asset.Name), ToJson(asset)))
		{
			error = "cannot write " + GetFilePath(asset.Name);
			return false;
		}
		return true;
	}

	bool TreeLibrary::RemoveFile(const std::string& name, std::string& error) const
	{
		std::error_code code;
		std::filesystem::remove(GetFilePath(name), code);
		if (code)
		{
			error = "cannot delete " + GetFilePath(name) + ": " + code.message();
			return false;
		}
		return true;
	}
}
