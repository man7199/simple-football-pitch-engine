#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ge::ai
{
	/** What a blackboard entry can hold. */
	using BlackboardValue = std::variant<std::monostate, bool, int, float, DirectX::XMFLOAT2, DirectX::XMFLOAT3>;

	/**
	 * An agent's working memory: named values that its behaviour tree's nodes write and read
	 * ("InterceptPoint", "MarkedId", "Urgency"). The tree's nodes do not talk to each other directly;
	 * one action computes a point and stores it, a later one moves there. That keeps nodes small and
	 * reusable, and it is what the AI debugger shows: everything an agent is thinking about, by name.
	 *
	 * A short list searched by name: an agent has a dozen or two entries, so this is faster than a hash
	 * map and keeps the order they were first written in (the debugger lists them that way).
	 */
	class Blackboard
	{
	public:
		struct Entry
		{
			std::string Key;
			BlackboardValue Value;
		};

		void Set(std::string_view key, const BlackboardValue& value);
		/** Removes the value: Has() is false and Get returns the fallback. */
		void Erase(std::string_view key);
		void Clear() { m_Entries.clear(); }

		bool Has(std::string_view key) const;

		/** The value, or fallback when there is none or it is of another type. */
		template <typename T>
		T Get(std::string_view key, T fallback = T()) const
		{
			if (const Entry* entry = Find(key))
			{
				if (const T* value = std::get_if<T>(&entry->Value))
				{
					return *value;
				}
			}
			return fallback;
		}

		const std::vector<Entry>& GetEntries() const { return m_Entries; }

		/** "true", "3", "1.25", "(120, -40)": for the debugger. */
		static std::string ToString(const BlackboardValue& value);

	private:
		const Entry* Find(std::string_view key) const;
		std::vector<Entry> m_Entries;
	};
}
