#include "scene/GameObject.h"

namespace ge
{
	GameObject::GameObject(Id id, std::string name)
		: m_Id(id)
		, m_Name(std::move(name))
	{
	}

	void GameObject::AttachComponent(std::unique_ptr<Component> component)
	{
		component->m_Owner = this;
		m_Components.push_back(std::move(component));
	}

	void GameObject::Update(float deltaSeconds)
	{
		for (const std::unique_ptr<Component>& component : m_Components)
		{
			component->Update(deltaSeconds);
		}
	}

	void GameObject::ValidateComponents()
	{
		for (const std::unique_ptr<Component>& component : m_Components)
		{
			component->OnValidate();
		}
	}

	std::unique_ptr<GameObject> GameObject::Clone(Id newId, std::string newName) const
	{
		std::unique_ptr<GameObject> copy = std::make_unique<GameObject>(newId, std::move(newName));
		copy->m_Active = m_Active;
		copy->m_Transform = m_Transform;
		for (const std::unique_ptr<Component>& component : m_Components)
		{
			copy->AttachComponent(component->Clone());
		}
		return copy;
	}
}
