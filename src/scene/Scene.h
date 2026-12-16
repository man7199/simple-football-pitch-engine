#pragma once

#include "scene/GameObject.h"

#include <memory>
#include <string>
#include <vector>

namespace ge
{
	/**
	 * All game objects that currently exist, in creation order (the order the hierarchy panel shows).
	 *
	 * Destroy() only marks an object. It is removed at the end of Scene::Update, so code that is in
	 * the middle of walking the object list (the editor's panels, a component's Update) never has an
	 * object deleted under it.
	 */
	class Scene
	{
	public:
		Scene() = default;
		Scene(const Scene&) = delete;
		Scene& operator=(const Scene&) = delete;

		/** A new empty object. The name is made unique ("Bot", "Bot 2", "Bot 3", ...). */
		GameObject& CreateObject(const std::string& name);

		/**
		 * An empty object with exactly this id and name, for loading a saved scene (ids must stay the
		 * same, because components refer to objects by id). Later CreateObject calls use higher ids.
		 */
		GameObject& CreateObjectWithId(GameObject::Id id, const std::string& name);

		/** A copy of the object with a new id and name, or null if the id is not found. */
		GameObject* Duplicate(GameObject::Id id);

		/** Removes the object at the end of this frame's Update. */
		void Destroy(GameObject::Id id);

		/** Removes every object right away. Not while iterating the objects. */
		void Clear();

		/** Null if there is no such object (any more). Objects marked for destruction are still found. */
		GameObject* Find(GameObject::Id id) const;

		const std::vector<std::unique_ptr<GameObject>>& GetObjects() const { return m_Objects; }

		/** Updates the active objects' components, then removes destroyed objects. */
		void Update(float deltaSeconds);

		/** name, or name followed by the lowest number that makes it unique. */
		std::string MakeUniqueName(const std::string& name) const;

		/** Finds the first component of type T on any object (e.g. the GameManagerComponent). */
		template <typename T>
		T* FindComponent() const
		{
			for (const std::unique_ptr<GameObject>& object : m_Objects)
			{
				if (T* component = object->GetComponent<T>())
				{
					return component;
				}
			}
			return nullptr;
		}

		// ---- Play mode ----

		/**
		 * Makes this scene an exact copy of another one: every object, with the same ids, names and
		 * components. The editor keeps such a copy while the game runs and copies it back on Stop, so
		 * nothing the game does (spawning, moving, destroying) survives into the edited scene.
		 */
		void CopyFrom(const Scene& other);

		/** Starts play mode: calls OnBeginPlay on the components of every object that exists now. */
		void BeginPlay();
		/** Calls OnEndPlay on every component and leaves play mode. */
		void EndPlay();
		bool IsPlaying() const { return m_Playing; }

	private:
		bool IsNameUsed(const std::string& name) const;
		void RemoveDestroyed();

		std::vector<std::unique_ptr<GameObject>> m_Objects;
		std::vector<GameObject::Id> m_PendingDestroy;
		GameObject::Id m_NextId = 1;	// 0 is GameObject::kInvalidId
		bool m_Playing = false;
	};
}
