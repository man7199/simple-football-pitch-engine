#include "render/MeshRenderer.h"

#include "core/Json.h"
#include "core/Log.h"
#include "render/MeshLibrary.h"

namespace ge
{
	void MeshRenderer::Save(JsonValue& out, const SerializationContext& context) const
	{
		out["visible"] = Visible;
		out["shadow"] = (uint32_t)Shadow;
		JsonValue parts = JsonValue::Array();
		for (const MeshPart& part : Parts)
		{
			JsonValue item = JsonValue::Object();
			item["name"] = part.Name;
			item["mesh"] = (context.Meshes != nullptr && part.Geometry != nullptr) ? context.Meshes->GetName(part.Geometry) : "";
			item["offset"] = MakeVector(part.Offset.x, part.Offset.y, part.Offset.z);
			item["scale"] = MakeVector(part.Scale.x, part.Scale.y, part.Scale.z);
			if (part.Rotation.x != 0.f || part.Rotation.y != 0.f || part.Rotation.z != 0.f)
			{
				item["rotation"] = MakeVector(part.Rotation.x, part.Rotation.y, part.Rotation.z);
			}
			item["color"] = MakeVector(part.Color.x, part.Color.y, part.Color.z);
			item["material"] = part.Material;
			item["gloss"] = part.Gloss;
			parts.Push(std::move(item));
		}
		out["parts"] = std::move(parts);
	}

	void MeshRenderer::Load(const JsonValue& in, const SerializationContext& context)
	{
		ReadField(in, "visible", Visible);
		uint32_t shadow = (uint32_t)Shadow;
		ReadField(in, "shadow", shadow);
		Shadow = shadow <= (uint32_t)ShadowCaster::Scenery ? (ShadowCaster)shadow : ShadowCaster::Object;
		Parts.clear();
		for (const JsonValue& item : in.Get("parts").GetItems())
		{
			MeshPart part;
			ReadField(item, "name", part.Name);
			std::string meshName;
			ReadField(item, "mesh", meshName);
			part.Geometry = context.Meshes != nullptr ? context.Meshes->Get(meshName) : nullptr;
			if (part.Geometry == nullptr && !meshName.empty())
			{
				GE_LOG("Scene: no mesh called '%s' (part '%s')", meshName.c_str(), part.Name.c_str());
			}
			ReadVector(item.Get("offset"), &part.Offset.x, 3);
			ReadVector(item.Get("scale"), &part.Scale.x, 3);
			ReadVector(item.Get("rotation"), &part.Rotation.x, 3);
			ReadVector(item.Get("color"), &part.Color.x, 3);
			ReadField(item, "material", part.Material);
			ReadField(item, "gloss", part.Gloss);
			Parts.push_back(std::move(part));
		}
	}
}
