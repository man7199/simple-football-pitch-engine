#pragma once

#include "scene/Component.h"
#include "scene/Transform.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ge
{
	/**
	 * Anything that exists in the scene: the ball, a player, later the goals and the referee. On its
	 * own it is only a name, an id and a transform; components give it everything else.
	 *
	 *   GameObject& ball = scene.CreateObject("Football");
	 *   ball.AddComponent<BallComponent>();
	 *   MeshRenderer& renderer = ball.AddComponent<MeshRenderer>();
	 *   if (BallComponent* b = object.GetComponent<BallComponent>()) { ... }
	 *
	 * Objects are owned by the Scene. Keep the Id rather than a pointer when something has to refer to
	 * an object across frames (the editor's selection does): the pointer dies with the object, the Id
	 * just stops being found.
	 */
	class Scene;

	class GameObject
	{
	public:
		using Id = uint32_t;
		static constexpr Id kInvalidId = 0;

		GameObject(Id id, std::string name);

		GameObject(const GameObject&) = delete;
		GameObject& operator=(const GameObject&) = delete;

		Id GetId() const { return m_Id; }

		const std::string& GetName() const { return m_Name; }
		void SetName(std::string name) { m_Name = std::move(name); }

		/** Inactive objects are neither updated nor drawn. */
		bool IsActive() const { return m_Active; }
		void SetActive(bool active) { m_Active = active; }

		/** The scene that owns the object (components use it to find or spawn other objects). */
		Scene* GetScene() const { return m_Scene; }

		Transform& GetTransform() { return m_Transform; }
		const Transform& GetTransform() const { return m_Transform; }

		template <typename T, typename... Args>
		T& AddComponent(Args&&... args)
		{
			std::unique_ptr<T> component = std::make_unique<T>(std::forward<Args>(args)...);
			T& reference = *component;
			AttachComponent(std::move(component));
			return reference;
		}

		/** Adds a component created elsewhere (the scene loader, which only knows the type by name). */
		Component& AddComponent(std::unique_ptr<Component> component)
		{
			Component& reference = *component;
			AttachComponent(std::move(component));
			return reference;
		}

		/** The first component of type T (or derived from it), or null. */
		template <typename T>
		T* GetComponent() const
		{
			for (const std::unique_ptr<Component>& component : m_Components)
			{
				if (T* typed = dynamic_cast<T*>(component.get()))
				{
					return typed;
				}
			}
			return nullptr;
		}

		const std::vector<std::unique_ptr<Component>>& GetComponents() const { return m_Components; }

		void Update(float deltaSeconds);

		/** Calls OnValidate on every component (after a change that affects all of them). */
		void ValidateComponents();

		/** A copy of this object, its transform and all its components, under a new id and name. */
		std::unique_ptr<GameObject> Clone(Id newId, std::string newName) const;

	private:
		friend class Scene;
		void AttachComponent(std::unique_ptr<Component> component);

		Scene* m_Scene = nullptr;	// set by Scene when it takes the object
		Id m_Id = kInvalidId;
		std::string m_Name;
		bool m_Active = true;
		Transform m_Transform;
		std::vector<std::unique_ptr<Component>> m_Components;
	};
}
