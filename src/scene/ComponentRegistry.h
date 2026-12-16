#pragma once

#include "scene/Component.h"

#include <memory>
#include <string>
#include <vector>

namespace ge
{
	/**
	 * Creates a component from its type name (Component::GetTypeName), for loading scene files.
	 *
	 * The engine registers its own components (Mesh Renderer) and the game registers its own at start-up
	 * (GameModule::Register), so the engine's scene loading never needs to know the game's classes. A new
	 * component type is registered once, and saving and loading work for it.
	 *
	 * Registered explicitly from code, not by static objects in each component's .cpp: the engine is a
	 * static library, and the linker drops files from a library that nothing refers to, together with
	 * any self-registering object in them.
	 */
	class ComponentRegistry
	{
	public:
		using Factory = std::unique_ptr<Component> (*)();

		static ComponentRegistry& Get();

		template <typename T>
		void Register(const char* typeName)
		{
			Add(typeName, []() -> std::unique_ptr<Component> { return std::make_unique<T>(); });
		}
		/** Replaces an earlier registration of the same name. */
		void Add(const std::string& typeName, Factory factory);

		/** Null for an unknown name (a file from a newer version, or a typo in a hand-edited file). */
		std::unique_ptr<Component> Create(const std::string& typeName) const;
		std::vector<std::string> GetTypeNames() const;

	private:
		struct Entry
		{
			std::string Name;
			Factory Create;
		};
		std::vector<Entry> m_Entries;
	};
}
