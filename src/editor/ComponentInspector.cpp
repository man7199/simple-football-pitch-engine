#include "editor/ComponentInspector.h"

#include "render/Mesh.h"
#include "render/MeshLibrary.h"
#include "render/MeshRenderer.h"
#include "scene/Component.h"
#include "scene/Scene.h"

#include "imgui.h"

#include <cmath>
#include <string>
#include <vector>

namespace ge::editor
{
	namespace
	{
		float LinearToSrgb(float c)
		{
			c = c < 0.f ? 0.f : c;
			return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
		}

		float SrgbToLinear(float c)
		{
			return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
		}

		struct InspectorEntry
		{
			std::string TypeName;
			InspectorFunction Draw;
		};

		std::vector<InspectorEntry>& GetInspectors()
		{
			static std::vector<InspectorEntry> inspectors;
			return inspectors;
		}

		bool DrawMeshRenderer(MeshRenderer& renderer, const MeshLibrary& meshes)
		{
			bool changed = ImGui::Checkbox("Visible", &renderer.Visible);
			int shadow = (int)renderer.Shadow;
			const char* shadowGroups[] = { "None", "Object (players, ball)", "Scenery (stands)" };
			if (ImGui::Combo("Casts shadow", &shadow, shadowGroups, 3))
			{
				renderer.Shadow = (ShadowCaster)shadow;
				changed = true;
			}
			ImGui::SetItemTooltip("Which group of shadow casters it is in: each group can be switched off\nin Grass and rendering > Shadows.");

			for (size_t i = 0; i < renderer.Parts.size(); ++i)
			{
				MeshPart& part = renderer.Parts[i];
				ImGui::PushID((int)i);
				const char* meshName = meshes.GetName(part.Geometry);
				if (ImGui::TreeNode("##part", "%s  (%s, %u triangles)", part.Name.c_str(), meshName, part.Geometry ? part.Geometry->GetTriangleCount() : 0u))
				{
					changed |= ImGui::DragFloat3("Offset (cm)", &part.Offset.x, 0.5f);
					changed |= ImGui::DragFloat3("Scale", &part.Scale.x, 0.01f, 0.01f, 1000.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
					changed |= ImGui::DragFloat3("Rotation (deg)", &part.Rotation.x, 0.5f, -180.f, 180.f, "%.1f");
					changed |= ColorEditLinear("Colour", part.Color);
					changed |= ImGui::SliderFloat("Gloss", &part.Gloss, 0.f, 1.f);

					int material = (int)part.Material;
					const char* materials[] = { "Plain", "Football panels" };
					if (ImGui::Combo("Material", &material, materials, 2))
					{
						part.Material = (uint32_t)material;
						changed = true;
					}
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
			return changed;
		}
	}

	void RegisterInspector(const std::string& typeName, InspectorFunction draw)
	{
		for (InspectorEntry& entry : GetInspectors())
		{
			if (entry.TypeName == typeName)
			{
				entry.Draw = std::move(draw);
				return;
			}
		}
		GetInspectors().push_back({ typeName, std::move(draw) });
	}

	void RegisterEngineInspectors()
	{
		RegisterInspector<MeshRenderer>("Mesh Renderer", [](MeshRenderer& renderer, const InspectorContext& context) { return DrawMeshRenderer(renderer, context.Meshes); });
	}

	/**
	 * A slot that refers to another object in the scene, like Unity's object fields: pick it from the
	 * list, or drag the object from the Hierarchy onto the slot. accepts() says which objects fit.
	 */
	bool ObjectSlot(const char* label, GameObject::Id& id, const Scene& scene, bool (*accepts)(const GameObject&))
	{
		bool changed = false;
		const GameObject* current = scene.Find(id);
		const char* preview = current != nullptr ? current->GetName().c_str() : (id == GameObject::kInvalidId ? "(none)" : "(missing)");

		if (ImGui::BeginCombo(label, preview))
		{
			if (ImGui::Selectable("(none)", id == GameObject::kInvalidId))
			{
				id = GameObject::kInvalidId;
				changed = true;
			}
			for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
			{
				if (!accepts(*object))
				{
					continue;
				}
				ImGui::PushID((int)object->GetId());
				if (ImGui::Selectable(object->GetName().c_str(), object->GetId() == id))
				{
					id = object->GetId();
					changed = true;
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}

		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kObjectPayload))
			{
				const GameObject::Id dropped = *static_cast<const GameObject::Id*>(payload->Data);
				const GameObject* object = scene.Find(dropped);
				if (object != nullptr && accepts(*object))
				{
					id = dropped;
					changed = true;
				}
			}
			ImGui::EndDragDropTarget();
		}
		ImGui::SetItemTooltip("Pick from the list, or drag an object here from the Hierarchy");
		return changed;
	}

	bool ColorEditLinear(const char* label, float linear[3])
	{
		float srgb[3] = { LinearToSrgb(linear[0]), LinearToSrgb(linear[1]), LinearToSrgb(linear[2]) };
		if (!ImGui::ColorEdit3(label, srgb))
		{
			return false;
		}
		for (int i = 0; i < 3; ++i)
		{
			linear[i] = SrgbToLinear(srgb[i]);
		}
		return true;
	}

	bool ColorEditLinear(const char* label, DirectX::XMFLOAT3& linear)
	{
		return ColorEditLinear(label, &linear.x);
	}

	bool DrawComponentInspector(Component& component, const InspectorContext& context)
	{
		const std::string typeName = component.GetTypeName();
		for (const InspectorEntry& entry : GetInspectors())
		{
			if (entry.TypeName == typeName)
			{
				return entry.Draw(component, context);
			}
		}
		ImGui::TextDisabled("No inspector for this component type.");
		return false;
	}
}
