#include "ai/Blackboard.h"

#include <cstdio>

namespace ge::ai
{
	void Blackboard::Set(std::string_view key, const BlackboardValue& value)
	{
		for (Entry& entry : m_Entries)
		{
			if (entry.Key == key)
			{
				entry.Value = value;
				return;
			}
		}
		m_Entries.push_back({ std::string(key), value });
	}

	void Blackboard::Erase(std::string_view key)
	{
		for (size_t i = 0; i < m_Entries.size(); ++i)
		{
			if (m_Entries[i].Key == key)
			{
				m_Entries.erase(m_Entries.begin() + (ptrdiff_t)i);
				return;
			}
		}
	}

	bool Blackboard::Has(std::string_view key) const
	{
		const Entry* entry = Find(key);
		return entry != nullptr && !std::holds_alternative<std::monostate>(entry->Value);
	}

	const Blackboard::Entry* Blackboard::Find(std::string_view key) const
	{
		for (const Entry& entry : m_Entries)
		{
			if (entry.Key == key)
			{
				return &entry;
			}
		}
		return nullptr;
	}

	std::string Blackboard::ToString(const BlackboardValue& value)
	{
		char text[64] = "-";
		if (const bool* b = std::get_if<bool>(&value))
		{
			std::snprintf(text, sizeof(text), "%s", *b ? "true" : "false");
		}
		else if (const int* i = std::get_if<int>(&value))
		{
			std::snprintf(text, sizeof(text), "%d", *i);
		}
		else if (const float* f = std::get_if<float>(&value))
		{
			std::snprintf(text, sizeof(text), "%.2f", *f);
		}
		else if (const DirectX::XMFLOAT2* v2 = std::get_if<DirectX::XMFLOAT2>(&value))
		{
			std::snprintf(text, sizeof(text), "(%.0f, %.0f)", v2->x, v2->y);
		}
		else if (const DirectX::XMFLOAT3* v3 = std::get_if<DirectX::XMFLOAT3>(&value))
		{
			std::snprintf(text, sizeof(text), "(%.0f, %.0f, %.0f)", v3->x, v3->y, v3->z);
		}
		return text;
	}
}
