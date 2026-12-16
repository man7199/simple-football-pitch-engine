#include "scene/SceneSerializer.h"

#include "core/Log.h"
#include "scene/ComponentRegistry.h"
#include "scene/Scene.h"

namespace ge::SceneSerializer
{
	JsonValue Save(const Scene& scene, const SerializationContext& context)
	{
		JsonValue root = JsonValue::Object();
		root["version"] = kVersion;

		JsonValue objects = JsonValue::Array();
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			JsonValue item = JsonValue::Object();
			item["id"] = object->GetId();
			item["name"] = object->GetName();
			item["active"] = object->IsActive();

			const Transform& t = object->GetTransform();
			JsonValue transform = JsonValue::Object();
			transform["position"] = MakeVector(t.Position.x, t.Position.y, t.Position.z);
			transform["yaw"] = t.Yaw;
			transform["pitch"] = t.Pitch;
			transform["roll"] = t.Roll;
			transform["scale"] = MakeVector(t.Scale.x, t.Scale.y, t.Scale.z);
			item["transform"] = std::move(transform);

			JsonValue components = JsonValue::Array();
			for (const std::unique_ptr<Component>& component : object->GetComponents())
			{
				JsonValue data = JsonValue::Object();
				data["type"] = component->GetTypeName();	// first, so the file reads well
				component->Save(data, context);
				components.Push(std::move(data));
			}
			item["components"] = std::move(components);
			objects.Push(std::move(item));
		}
		root["objects"] = std::move(objects);
		return root;
	}

	bool Load(const JsonValue& json, Scene& scene, const SerializationContext& context, std::string& error)
	{
		if (!json.IsObject() || !json.Get("objects").IsArray())
		{
			error = "not a scene file (no \"objects\" list)";
			return false;
		}
		const int version = json.Get("version").AsInt(0);
		if (version > kVersion)
		{
			GE_LOG("Scene file version %d is newer than this engine (%d); loading what it understands", version, kVersion);
		}

		scene.Clear();
		for (const JsonValue& item : json.Get("objects").GetItems())
		{
			const GameObject::Id id = item.Get("id").AsUInt(0);
			if (id == GameObject::kInvalidId || scene.Find(id) != nullptr)
			{
				GE_LOG("Scene: skipped an object with a missing or repeated id (%u)", id);
				continue;
			}
			std::string name = "Object";
			ReadField(item, "name", name);
			GameObject& object = scene.CreateObjectWithId(id, name);

			bool active = true;
			ReadField(item, "active", active);
			object.SetActive(active);

			Transform& t = object.GetTransform();
			const JsonValue& transform = item.Get("transform");
			ReadVector(transform.Get("position"), &t.Position.x, 3);
			ReadField(transform, "yaw", t.Yaw);
			ReadField(transform, "pitch", t.Pitch);
			ReadField(transform, "roll", t.Roll);
			ReadVector(transform.Get("scale"), &t.Scale.x, 3);

			for (const JsonValue& data : item.Get("components").GetItems())
			{
				const std::string& type = data.Get("type").AsString();
				std::unique_ptr<Component> component = ComponentRegistry::Get().Create(type);
				if (component == nullptr)
				{
					GE_LOG("Scene: unknown component type '%s' on '%s', skipped", type.c_str(), name.c_str());
					continue;
				}
				Component& added = object.AddComponent(std::move(component));
				added.Load(data, context);
			}
		}
		return true;
	}
}
