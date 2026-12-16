#include "scene/Scene.h"

#include <algorithm>

namespace ge
{
	GameObject& Scene::CreateObject(const std::string& name)
	{
		m_Objects.push_back(std::make_unique<GameObject>(m_NextId++, MakeUniqueName(name)));
		m_Objects.back()->m_Scene = this;
		return *m_Objects.back();
	}

	GameObject& Scene::CreateObjectWithId(GameObject::Id id, const std::string& name)
	{
		m_Objects.push_back(std::make_unique<GameObject>(id, name));
		m_Objects.back()->m_Scene = this;
		m_NextId = std::max(m_NextId, id + 1);
		return *m_Objects.back();
	}

	GameObject* Scene::Duplicate(GameObject::Id id)
	{
		const GameObject* original = Find(id);
		if (original == nullptr)
		{
			return nullptr;
		}
		m_Objects.push_back(original->Clone(m_NextId++, MakeUniqueName(original->GetName())));
		m_Objects.back()->m_Scene = this;
		return m_Objects.back().get();
	}

	void Scene::Destroy(GameObject::Id id)
	{
		if (Find(id) != nullptr && std::find(m_PendingDestroy.begin(), m_PendingDestroy.end(), id) == m_PendingDestroy.end())
		{
			m_PendingDestroy.push_back(id);
		}
	}

	void Scene::Clear()
	{
		m_Objects.clear();
		m_PendingDestroy.clear();
	}

	void Scene::CopyFrom(const Scene& other)
	{
		Clear();
		for (const std::unique_ptr<GameObject>& object : other.m_Objects)
		{
			m_Objects.push_back(object->Clone(object->GetId(), object->GetName()));
			m_Objects.back()->m_Scene = this;
		}
		m_NextId = other.m_NextId;
		m_Playing = false;
	}

	void Scene::BeginPlay()
	{
		m_Playing = true;
		// Only the objects that exist now: OnBeginPlay may spawn more, which would move the vector.
		const size_t count = m_Objects.size();
		for (size_t i = 0; i < count; ++i)
		{
			for (const std::unique_ptr<Component>& component : m_Objects[i]->GetComponents())
			{
				component->OnBeginPlay();
			}
		}
	}

	void Scene::EndPlay()
	{
		for (size_t i = 0; i < m_Objects.size(); ++i)
		{
			for (const std::unique_ptr<Component>& component : m_Objects[i]->GetComponents())
			{
				component->OnEndPlay();
			}
		}
		m_Playing = false;
	}

	GameObject* Scene::Find(GameObject::Id id) const
	{
		for (const std::unique_ptr<GameObject>& object : m_Objects)
		{
			if (object->GetId() == id)
			{
				return object.get();
			}
		}
		return nullptr;
	}

	void Scene::Update(float deltaSeconds)
	{
		// Index loop: a component may create objects while updating, which can reallocate the vector.
		for (size_t i = 0; i < m_Objects.size(); ++i)
		{
			if (m_Objects[i]->IsActive())
			{
				m_Objects[i]->Update(deltaSeconds);
			}
		}
		RemoveDestroyed();
	}

	void Scene::RemoveDestroyed()
	{
		if (m_PendingDestroy.empty())
		{
			return;
		}
		std::erase_if(m_Objects, [this](const std::unique_ptr<GameObject>& object)
		{
			return std::find(m_PendingDestroy.begin(), m_PendingDestroy.end(), object->GetId()) != m_PendingDestroy.end();
		});
		m_PendingDestroy.clear();
	}

	bool Scene::IsNameUsed(const std::string& name) const
	{
		for (const std::unique_ptr<GameObject>& object : m_Objects)
		{
			if (object->GetName() == name)
			{
				return true;
			}
		}
		return false;
	}

	std::string Scene::MakeUniqueName(const std::string& name) const
	{
		// "Bot 3" duplicated should become "Bot 4", not "Bot 3 2": strip a trailing number first.
		std::string base = name;
		const size_t space = base.find_last_of(' ');
		if (space != std::string::npos && space + 1 < base.size()
			&& std::all_of(base.begin() + (ptrdiff_t)space + 1, base.end(), [](char c) { return c >= '0' && c <= '9'; }))
		{
			base.resize(space);
		}

		if (!IsNameUsed(base))
		{
			return base;
		}
		for (int number = 2;; ++number)
		{
			std::string candidate = base + " " + std::to_string(number);
			if (!IsNameUsed(candidate))
			{
				return candidate;
			}
		}
	}
}
