#include "render/ModelImport.h"

#include <algorithm>
#include <cgltf.h>
#include <cmath>
#include <map>
#include <memory>

using namespace DirectX;

namespace ge
{
	namespace
	{
		/** glTF metres, Y up, facing +Z -> engine centimetres, Z up, facing +X, +Y to the right. */
		XMFLOAT3 ToEngine(const XMFLOAT3& p, float scale)
		{
			return { p.z * scale, -p.x * scale, p.y * scale };
		}

		/**
		 * A node's matrix in the file, row-vector form (DirectXMath: v * M). cgltf gives column-major
		 * arrays for column vectors; read row by row they are already the transpose we want.
		 */
		XMMATRIX NodeWorld(const cgltf_node* node)
		{
			float m[16];
			cgltf_node_transform_world(node, m);
			return XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(m));
		}

		struct FileCloser
		{
			void operator()(cgltf_data* data) const { cgltf_free(data); }
		};

		const cgltf_accessor* FindAttribute(const cgltf_primitive& primitive, cgltf_attribute_type type, int set)
		{
			for (cgltf_size i = 0; i < primitive.attributes_count; ++i)
			{
				if (primitive.attributes[i].type == type && primitive.attributes[i].index == set)
				{
					return primitive.attributes[i].data;
				}
			}
			return nullptr;
		}
	}

	bool ImportModel(const std::string& path, ImportedModel& out, std::string& error)
	{
		out = ImportedModel();
		cgltf_options options = {};
		cgltf_data* raw = nullptr;
		if (cgltf_parse_file(&options, path.c_str(), &raw) != cgltf_result_success)
		{
			error = "Cannot read " + path + " (not found, or not a glTF file)";
			return false;
		}
		std::unique_ptr<cgltf_data, FileCloser> data(raw);
		if (cgltf_load_buffers(&options, data.get(), path.c_str()) != cgltf_result_success)
		{
			error = "Cannot load the buffers of " + path + " (is its .bin next to it?)";
			return false;
		}
		if (cgltf_validate(data.get()) != cgltf_result_success)
		{
			error = path + " is not a valid glTF file";
			return false;
		}
		constexpr float kScale = 100.f;	// metres -> cm

		// ---- The joints: every node any skin uses, parents before children ----
		std::map<const cgltf_node*, int> jointOf;
		std::vector<const cgltf_node*> jointNodes;
		for (cgltf_size s = 0; s < data->skins_count; ++s)
		{
			for (cgltf_size j = 0; j < data->skins[s].joints_count; ++j)
			{
				const cgltf_node* node = data->skins[s].joints[j];
				if (jointOf.emplace(node, 0).second)
				{
					jointNodes.push_back(node);
				}
			}
		}
		auto depthOf = [](const cgltf_node* node)
		{
			int depth = 0;
			for (const cgltf_node* n = node->parent; n != nullptr; n = n->parent)
			{
				++depth;
			}
			return depth;
		};
		std::stable_sort(jointNodes.begin(), jointNodes.end(), [&](const cgltf_node* a, const cgltf_node* b) { return depthOf(a) < depthOf(b); });
		for (size_t i = 0; i < jointNodes.size(); ++i)
		{
			jointOf[jointNodes[i]] = (int)i;
		}
		for (const cgltf_node* node : jointNodes)
		{
			ImportedJoint joint;
			joint.Name = node->name != nullptr ? node->name : "";
			for (const cgltf_node* n = node->parent; n != nullptr; n = n->parent)
			{
				const auto found = jointOf.find(n);
				if (found != jointOf.end())
				{
					joint.Parent = found->second;
					break;
				}
			}
			XMFLOAT3 position;
			XMStoreFloat3(&position, NodeWorld(node).r[3]);
			joint.Position = ToEngine(position, kScale);
			out.Joints.push_back(joint);
		}

		// ---- Materials: [0] for none ----
		out.Materials.push_back("");
		for (cgltf_size m = 0; m < data->materials_count; ++m)
		{
			out.Materials.push_back(data->materials[m].name != nullptr ? data->materials[m].name : "");
		}

		// ---- The meshes, as they stand ----
		for (cgltf_size n = 0; n < data->nodes_count; ++n)
		{
			const cgltf_node& node = data->nodes[n];
			if (node.mesh == nullptr)
			{
				continue;
			}
			const cgltf_skin* skin = node.skin;
			// A skinned mesh goes by its joints; any other hangs on its nearest ancestor that is a joint.
			std::vector<XMMATRIX> jointMatrices;
			if (skin != nullptr)
			{
				for (cgltf_size j = 0; j < skin->joints_count; ++j)
				{
					float inverseBind[16] = { 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f };
					if (skin->inverse_bind_matrices != nullptr)
					{
						cgltf_accessor_read_float(skin->inverse_bind_matrices, j, inverseBind, 16);
					}
					jointMatrices.push_back(XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(inverseBind)) * NodeWorld(skin->joints[j]));
				}
			}
			int holder = -1;
			for (const cgltf_node* a = &node; a != nullptr && skin == nullptr; a = a->parent)
			{
				const auto found = jointOf.find(a);
				if (found != jointOf.end())
				{
					holder = found->second;
					break;
				}
			}
			const XMMATRIX nodeWorld = NodeWorld(&node);

			for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p)
			{
				const cgltf_primitive& primitive = node.mesh->primitives[p];
				const cgltf_accessor* positions = FindAttribute(primitive, cgltf_attribute_type_position, 0);
				if (primitive.type != cgltf_primitive_type_triangles || positions == nullptr)
				{
					continue;
				}
				const cgltf_accessor* normals = FindAttribute(primitive, cgltf_attribute_type_normal, 0);
				const cgltf_accessor* joints = skin != nullptr ? FindAttribute(primitive, cgltf_attribute_type_joints, 0) : nullptr;
				const cgltf_accessor* weights = skin != nullptr ? FindAttribute(primitive, cgltf_attribute_type_weights, 0) : nullptr;
				const uint16_t material = primitive.material != nullptr ? (uint16_t)(1 + (primitive.material - data->materials)) : 0;
				const uint32_t base = (uint32_t)out.Vertices.size();

				for (cgltf_size v = 0; v < positions->count; ++v)
				{
					float position[3] = {};
					float normal[3] = { 0.f, 1.f, 0.f };
					cgltf_accessor_read_float(positions, v, position, 3);
					if (normals != nullptr)
					{
						cgltf_accessor_read_float(normals, v, normal, 3);
					}
					ImportedVertex vertex;
					vertex.Material = material;
					XMMATRIX place = nodeWorld;
					if (joints != nullptr && weights != nullptr)
					{
						cgltf_uint index[4] = {};
						float weight[4] = {};
						cgltf_accessor_read_uint(joints, v, index, 4);
						cgltf_accessor_read_float(weights, v, weight, 4);
						const float total = weight[0] + weight[1] + weight[2] + weight[3];
						XMMATRIX blend = XMMatrixSet(0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f);
						for (int k = 0; k < 4 && total > 0.f; ++k)
						{
							if (weight[k] <= 0.f || index[k] >= jointMatrices.size())
							{
								continue;
							}
							const float w = weight[k] / total;
							blend += jointMatrices[index[k]] * w;
							vertex.Joints[k] = (uint16_t)jointOf[skin->joints[index[k]]];
							vertex.Weights[k] = w;
							out.Joints[vertex.Joints[k]].Weighted = true;
						}
						if (total > 0.f)
						{
							place = blend;
						}
					}
					else if (holder >= 0)
					{
						vertex.Joints[0] = (uint16_t)holder;
						vertex.Weights[0] = 1.f;
						out.Joints[(size_t)holder].Weighted = true;
					}
					XMFLOAT3 placed;
					XMStoreFloat3(&placed, XMVector3TransformCoord(XMVectorSet(position[0], position[1], position[2], 1.f), place));
					XMFLOAT3 turned;
					XMStoreFloat3(&turned, XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(normal[0], normal[1], normal[2], 0.f), place)));
					vertex.Position = ToEngine(placed, kScale);
					vertex.Normal = ToEngine(turned, 1.f);
					out.Vertices.push_back(vertex);
				}

				if (primitive.indices != nullptr)
				{
					for (cgltf_size i = 0; i + 2 < primitive.indices->count; i += 3)
					{
						for (int k = 0; k < 3; ++k)
						{
							out.Indices.push_back(base + (uint32_t)cgltf_accessor_read_index(primitive.indices, i + (cgltf_size)k));
						}
					}
				}
				else
				{
					for (uint32_t i = 0; i + 2 < (uint32_t)positions->count; i += 3)
					{
						out.Indices.insert(out.Indices.end(), { base + i, base + i + 1, base + i + 2 });
					}
				}
			}
		}

		if (out.Vertices.empty() || out.Indices.empty())
		{
			error = path + " has no triangle meshes";
			return false;
		}

		// ---- Winding: this engine wants cross(b - a, c - a) pointing out of the surface. The axis
		// swap above mirrors the model, so most files come out the other way round: count and turn. ----
		size_t outward = 0;
		for (size_t t = 0; t + 2 < out.Indices.size(); t += 3)
		{
			const XMVECTOR a = XMLoadFloat3(&out.Vertices[out.Indices[t]].Position);
			const XMVECTOR b = XMLoadFloat3(&out.Vertices[out.Indices[t + 1]].Position);
			const XMVECTOR c = XMLoadFloat3(&out.Vertices[out.Indices[t + 2]].Position);
			const XMVECTOR normal = XMLoadFloat3(&out.Vertices[out.Indices[t]].Normal) + XMLoadFloat3(&out.Vertices[out.Indices[t + 1]].Normal)
				+ XMLoadFloat3(&out.Vertices[out.Indices[t + 2]].Normal);
			outward += XMVectorGetX(XMVector3Dot(XMVector3Cross(b - a, c - a), normal)) > 0.f ? 1 : 0;
		}
		if (outward * 2 < out.Indices.size() / 3)
		{
			for (size_t t = 0; t + 2 < out.Indices.size(); t += 3)
			{
				std::swap(out.Indices[t + 1], out.Indices[t + 2]);
			}
		}

		out.BoundsMin = out.BoundsMax = out.Vertices[0].Position;
		for (const ImportedVertex& vertex : out.Vertices)
		{
			const XMFLOAT3& p = vertex.Position;
			out.BoundsMin = { std::min(out.BoundsMin.x, p.x), std::min(out.BoundsMin.y, p.y), std::min(out.BoundsMin.z, p.z) };
			out.BoundsMax = { std::max(out.BoundsMax.x, p.x), std::max(out.BoundsMax.y, p.y), std::max(out.BoundsMax.z, p.z) };
		}
		return true;
	}
}
