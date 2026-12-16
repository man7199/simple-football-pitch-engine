#pragma once

#include <memory>

namespace ge
{
	class GameObject;
	class JsonValue;
	class MeshLibrary;

	/** What components may need to turn references into names and back when saving and loading. */
	struct SerializationContext
	{
		const MeshLibrary* Meshes = nullptr;	// MeshRenderer saves mesh names, not pointers
	};

	/**
	 * A piece of behaviour or data attached to a GameObject: how it is drawn (MeshRenderer), that it
	 * is a ball (BallComponent), a player (BotComponent), and later physics bodies and AI.
	 *
	 * This is the "game object + components" model of Unity and Unreal's actors, not an ECS: each
	 * component is a C++ object with virtual functions. It is the easiest model to read and debug, and
	 * a football match has tens of objects, not tens of thousands, so the cost of virtual calls and
	 * scattered memory does not matter here.
	 *
	 * Engine code does not depend on the editor: drawing a component in the inspector lives in
	 * editor/ComponentInspector.cpp. A component only gets OnValidate() to react to edits.
	 */
	class Component
	{
	public:
		virtual ~Component() = default;

		/** Shown as the component's header in the inspector. */
		virtual const char* GetTypeName() const = 0;

		/** A copy for GameObject::Clone (duplicating an object). The copy gets its new owner afterwards. */
		virtual std::unique_ptr<Component> Clone() const = 0;

		/** Called once per frame by Scene::Update, in edit mode as well as in play mode (see Scene::IsPlaying). */
		virtual void Update(float /*deltaSeconds*/) {}

		/**
		 * Called when the game starts (Play) and stops. Objects created during OnBeginPlay (spawned
		 * players) do not get the call themselves. Everything play mode changes is thrown away on Stop:
		 * the editor restores the scene as it was before Play.
		 */
		virtual void OnBeginPlay() {}
		virtual void OnEndPlay() {}

		/**
		 * Writes the component's settings into a JSON object (the scene file). Play-mode state is not
		 * saved. Load reads them back; keys that are missing keep their defaults, so old scene files
		 * still load after a component gains a new setting. The type is saved by SceneSerializer from
		 * GetTypeName(), and ComponentRegistry creates the right class from it.
		 */
		virtual void Save(JsonValue& /*out*/, const SerializationContext& /*context*/) const {}
		virtual void Load(const JsonValue& /*in*/, const SerializationContext& /*context*/) {}

		/**
		 * Called after something changed the component's settings (the inspector, a prefab), so it can
		 * update what depends on them, e.g. a bot repaints its kit when the team changes.
		 */
		virtual void OnValidate() {}

		/** How far above the ground the object's origin sits when it rests there (a ball: its radius). */
		virtual float GetGroundClearance() const { return 0.f; }

		GameObject* GetOwner() const { return m_Owner; }

	private:
		friend class GameObject;
		GameObject* m_Owner = nullptr;
	};
}
