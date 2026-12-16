#pragma once

#include "scene/GameObject.h"

#include <DirectXMath.h>
#include <functional>
#include <string>

namespace ge
{
	class Component;
	class MeshLibrary;
	class Scene;

	/**
	 * The inspector's view of each component type. Kept in the editor so component code never depends on
	 * the UI library: a build without the editor would simply leave these files out.
	 *
	 * Inspectors are registered by component type name, the engine's own here (RegisterEngineInspectors)
	 * and the game's by the game (GameModule::Register). The editor draws whichever matches.
	 */
	namespace editor
	{
		/** What an inspector may need besides the component. */
		struct InspectorContext
		{
			const MeshLibrary& Meshes;
			const Scene& SceneToShow;
		};

		/** Draws the component's settings; true if the user changed any (the editor then calls OnValidate). */
		using InspectorFunction = std::function<bool(Component& component, const InspectorContext& context)>;

		void RegisterInspector(const std::string& typeName, InspectorFunction draw);

		/** The same for a concrete type: draw gets the component already as a T. */
		template <typename T>
		void RegisterInspector(const std::string& typeName, bool (*draw)(T&, const InspectorContext&))
		{
			RegisterInspector(typeName, [draw](Component& component, const InspectorContext& context) { return draw(static_cast<T&>(component), context); });
		}

		void RegisterEngineInspectors();

		/** Draws the registered inspector of the component's type (by Component::GetTypeName). */
		bool DrawComponentInspector(Component& component, const InspectorContext& context);

		/** Drag-and-drop payload type for a GameObject::Id dragged out of the Hierarchy. */
		inline constexpr const char* kObjectPayload = "GE_OBJECT";

		/**
		 * A slot that refers to another object in the scene, like Unity's object fields: pick it from the
		 * list, or drag the object from the Hierarchy onto the slot. accepts() says which objects fit.
		 */
		bool ObjectSlot(const char* label, GameObject::Id& id, const Scene& scene, bool (*accepts)(const GameObject&));

		/**
		 * A colour picker for a linear colour. The engine stores colours linear (that is what lighting
		 * maths needs), but people pick colours in sRGB, the way they appear on screen and in every
		 * paint program. This converts both ways so the picker shows what you will see.
		 */
		bool ColorEditLinear(const char* label, float linear[3]);
		bool ColorEditLinear(const char* label, DirectX::XMFLOAT3& linear);
	}
}
