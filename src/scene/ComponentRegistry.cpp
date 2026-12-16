#include "scene/ComponentRegistry.h"

namespace ge
{
	ComponentRegistry& ComponentRegistry::Get()
	{
		static ComponentRegistry registry;
		return registry;
	}

	void ComponentRegistry::Add(const std::string& typeName, Factory factory)
	{
		for (Entry& entry : m_Entries)
		{
			if (entry.Name == typeName)
			{
				entry.Create = factory;
				return;
			}
		}
		m_Entries.push_back({ typeName, factory });
	}

	std::unique_ptr<Component> ComponentRegistry::Create(const std::string& typeName) const
	{
		for (const Entry& entry : m_Entries)
		{
			if (entry.Name == typeName)
			{
				return entry.Create();
			}
		}
		return nullptr;
	}

	std::vector<std::string> ComponentRegistry::GetTypeNames() const
	{
		std::vector<std::string> names;
		for (const Entry& entry : m_Entries)
		{
			names.push_back(entry.Name);
		}
		return names;
	}
}
