#include "scene/SceneSerializer.h"

#include "core/Json.h"
#include "core/Log.h"
#include "scene/ComponentRegistry.h"
#include "scene/Scene.h"

namespace ge::SceneSerializer
{
	Json Save(const Scene& scene, const SerializationContext& context)
	{
		Json root = Json::object();
		root["version"] = kVersion;

		Json objects = Json::array();
		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			Json item = Json::object();
			item["id"] = object->GetId();
			item["name"] = object->GetName();
			item["active"] = object->IsActive();

			const Transform& t = object->GetTransform();
			Json transform = Json::object();
			transform["position"] = MakeVector(t.Position.x, t.Position.y, t.Position.z);
			transform["yaw"] = t.Yaw;
			transform["pitch"] = t.Pitch;
			transform["roll"] = t.Roll;
			transform["scale"] = MakeVector(t.Scale.x, t.Scale.y, t.Scale.z);
			item["transform"] = std::move(transform);

			Json components = Json::array();
			for (const std::unique_ptr<Component>& component : object->GetComponents())
			{
				Json data = Json::object();
				data["type"] = component->GetTypeName();	// first, so the file reads well
				component->Save(data, context);
				components.push_back(std::move(data));
			}
			item["components"] = std::move(components);
			objects.push_back(std::move(item));
		}
		root["objects"] = std::move(objects);
		return root;
	}

	bool Load(const Json& json, Scene& scene, const SerializationContext& context, std::string& error)
	{
		if (!json.is_object() || !JsonGet(json, "objects").is_array())
		{
			error = "not a scene file (no \"objects\" list)";
			return false;
		}
		const int version = JsonInt(JsonGet(json, "version"), 0);
		if (version > kVersion)
		{
			GE_LOG("Scene file version %d is newer than this engine (%d); loading what it understands", version, kVersion);
		}

		scene.Clear();
		for (const Json& item : JsonItems(JsonGet(json, "objects")))
		{
			const GameObject::Id id = JsonUInt(JsonGet(item, "id"), 0);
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
			const Json& transform = JsonGet(item, "transform");
			ReadVector(JsonGet(transform, "position"), &t.Position.x, 3);
			ReadField(transform, "yaw", t.Yaw);
			ReadField(transform, "pitch", t.Pitch);
			ReadField(transform, "roll", t.Roll);
			ReadVector(JsonGet(transform, "scale"), &t.Scale.x, 3);

			for (const Json& data : JsonItems(JsonGet(item, "components")))
			{
				const std::string& type = JsonString(JsonGet(data, "type"));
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
