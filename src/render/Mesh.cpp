#include "render/Mesh.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge
{
	uint32_t MeshData::AddVertex(const XMFLOAT3& position, const XMFLOAT3& normal)
	{
		Vertices.push_back({ position, normal });
		return (uint32_t)Vertices.size() - 1;
	}

	void MeshData::AddTriangle(uint32_t a, uint32_t b, uint32_t c)
	{
		const XMVECTOR pa = XMLoadFloat3(&Vertices[a].Position);
		const XMVECTOR pb = XMLoadFloat3(&Vertices[b].Position);
		const XMVECTOR pc = XMLoadFloat3(&Vertices[c].Position);
		const XMVECTOR faceNormal = XMVector3Cross(XMVectorSubtract(pb, pa), XMVectorSubtract(pc, pa));
		if (XMVectorGetX(XMVector3LengthSq(faceNormal)) < 1e-12f)
		{
			return;	// no area: two corners are the same point
		}

		const XMVECTOR outward = XMVectorAdd(XMVectorAdd(XMLoadFloat3(&Vertices[a].Normal), XMLoadFloat3(&Vertices[b].Normal)), XMLoadFloat3(&Vertices[c].Normal));
		if (XMVectorGetX(XMVector3Dot(faceNormal, outward)) < 0.f)
		{
			std::swap(b, c);
		}
		Indices.push_back(a);
		Indices.push_back(b);
		Indices.push_back(c);
	}

	void MeshData::Append(const MeshData& other, const XMFLOAT3& offset)
	{
		const uint32_t base = (uint32_t)Vertices.size();
		Vertices.reserve(Vertices.size() + other.Vertices.size());
		for (const MeshVertex& vertex : other.Vertices)
		{
			Vertices.push_back({ { vertex.Position.x + offset.x, vertex.Position.y + offset.y, vertex.Position.z + offset.z }, vertex.Normal });
		}
		Indices.reserve(Indices.size() + other.Indices.size());
		for (uint32_t index : other.Indices)
		{
			Indices.push_back(base + index);
		}
	}

	void MeshData::AppendBox(const XMFLOAT3& centre, const XMFLOAT3& halfExtents)
	{
		Append(MeshBuilder::Box(halfExtents), centre);
	}

	namespace
	{
		/**
		 * Joins consecutive rings of vertices into quads (two triangles each). Every ring has slices + 1
		 * vertices: the first and last are at the same place with the same normal, which keeps the
		 * index arithmetic simple (and would carry a texture seam later).
		 */
		void ConnectRings(MeshData& data, uint32_t firstVertex, uint32_t ringCount, uint32_t slices)
		{
			const uint32_t ringSize = slices + 1;
			for (uint32_t ring = 0; ring + 1 < ringCount; ++ring)
			{
				for (uint32_t slice = 0; slice < slices; ++slice)
				{
					const uint32_t a = firstVertex + ring * ringSize + slice;
					const uint32_t b = a + 1;
					const uint32_t c = a + ringSize;
					const uint32_t d = c + 1;
					data.AddTriangle(a, c, b);
					data.AddTriangle(b, c, d);
				}
			}
		}

		/** One ring at polar angle theta (0 = +Z pole), moved up or down by zOffset. */
		void AddRing(MeshData& data, float radius, float theta, float zOffset, uint32_t slices)
		{
			const float ringRadius = std::sin(theta);
			const float z = std::cos(theta);
			for (uint32_t slice = 0; slice <= slices; ++slice)
			{
				const float phi = XM_2PI * (float)slice / (float)slices;
				const XMFLOAT3 normal = { ringRadius * std::cos(phi), ringRadius * std::sin(phi), z };
				const XMFLOAT3 position = { normal.x * radius, normal.y * radius, normal.z * radius + zOffset };
				data.AddVertex(position, normal);
			}
		}
	}

	namespace MeshBuilder
	{
		MeshData Sphere(float radius, uint32_t slices, uint32_t stacks)
		{
			MeshData data;
			for (uint32_t stack = 0; stack <= stacks; ++stack)
			{
				AddRing(data, radius, XM_PI * (float)stack / (float)stacks, 0.f, slices);
			}
			ConnectRings(data, 0, stacks + 1, slices);
			return data;
		}

		MeshData Capsule(float radius, float height, uint32_t slices, uint32_t stacksPerCap)
		{
			// Two half spheres pulled apart; the band between their equators is the cylinder.
			const float halfCylinder = std::max(0.f, 0.5f * height - radius);
			MeshData data;
			for (uint32_t stack = 0; stack <= stacksPerCap; ++stack)
			{
				AddRing(data, radius, XM_PIDIV2 * (float)stack / (float)stacksPerCap, halfCylinder, slices);
			}
			for (uint32_t stack = 0; stack <= stacksPerCap; ++stack)
			{
				AddRing(data, radius, XM_PIDIV2 + XM_PIDIV2 * (float)stack / (float)stacksPerCap, -halfCylinder, slices);
			}
			ConnectRings(data, 0, 2 * (stacksPerCap + 1), slices);
			return data;
		}

		MeshData Box(const XMFLOAT3& halfExtents)
		{
			MeshData data;
			// For each face: its normal and two axes along it.
			const XMFLOAT3 axes[3] = { { 1.f, 0.f, 0.f }, { 0.f, 1.f, 0.f }, { 0.f, 0.f, 1.f } };
			for (int axis = 0; axis < 3; ++axis)
			{
				for (float sign : { 1.f, -1.f })
				{
					const XMVECTOR normal = XMVectorScale(XMLoadFloat3(&axes[axis]), sign);
					const XMVECTOR u = XMLoadFloat3(&axes[(axis + 1) % 3]);
					const XMVECTOR v = XMLoadFloat3(&axes[(axis + 2) % 3]);
					const XMVECTOR extents = XMLoadFloat3(&halfExtents);

					XMFLOAT3 normal3;
					XMStoreFloat3(&normal3, normal);
					uint32_t corners[4];
					int index = 0;
					for (float su : { -1.f, 1.f })
					{
						for (float sv : { -1.f, 1.f })
						{
							const XMVECTOR unitCorner = XMVectorAdd(normal, XMVectorAdd(XMVectorScale(u, su), XMVectorScale(v, sv)));
							XMFLOAT3 position;
							XMStoreFloat3(&position, XMVectorMultiply(unitCorner, extents));
							corners[index++] = data.AddVertex(position, normal3);
						}
					}
					// corners: (-u,-v) (-u,+v) (+u,-v) (+u,+v)
					data.AddTriangle(corners[0], corners[1], corners[2]);
					data.AddTriangle(corners[2], corners[1], corners[3]);
				}
			}
			return data;
		}
	}

	void Mesh::Create(GpuDevice& device, const MeshData& data, const std::wstring& debugName)
	{
		GE_ASSERT(!data.Vertices.empty() && !data.Indices.empty(), "Empty mesh");

		const UINT64 vertexBytes = sizeof(MeshVertex) * data.Vertices.size();
		const UINT64 indexBytes = sizeof(uint32_t) * data.Indices.size();

		m_VertexBuffer = device.CreateBuffer(vertexBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON, (debugName + L".Vertices").c_str());
		m_IndexBuffer = device.CreateBuffer(indexBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON, (debugName + L".Indices").c_str());
		device.UploadBuffer(m_VertexBuffer.Get(), data.Vertices.data(), vertexBytes, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
		device.UploadBuffer(m_IndexBuffer.Get(), data.Indices.data(), indexBytes, D3D12_RESOURCE_STATE_INDEX_BUFFER);

		m_VertexView.BufferLocation = m_VertexBuffer->GetGPUVirtualAddress();
		m_VertexView.SizeInBytes = (UINT)vertexBytes;
		m_VertexView.StrideInBytes = sizeof(MeshVertex);

		m_IndexView.BufferLocation = m_IndexBuffer->GetGPUVirtualAddress();
		m_IndexView.SizeInBytes = (UINT)indexBytes;
		m_IndexView.Format = DXGI_FORMAT_R32_UINT;

		m_IndexCount = (uint32_t)data.Indices.size();

		m_BoundingRadius = 0.f;
		m_BoundsMin = data.Vertices[0].Position;
		m_BoundsMax = data.Vertices[0].Position;
		for (const MeshVertex& vertex : data.Vertices)
		{
			const XMFLOAT3& p = vertex.Position;
			m_BoundingRadius = std::max(m_BoundingRadius, std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z));
			m_BoundsMin = { std::min(m_BoundsMin.x, p.x), std::min(m_BoundsMin.y, p.y), std::min(m_BoundsMin.z, p.z) };
			m_BoundsMax = { std::max(m_BoundsMax.x, p.x), std::max(m_BoundsMax.y, p.y), std::max(m_BoundsMax.z, p.z) };
		}
	}

	void Mesh::Draw(ID3D12GraphicsCommandList* commandList) const
	{
		commandList->IASetVertexBuffers(0, 1, &m_VertexView);
		commandList->IASetIndexBuffer(&m_IndexView);
		commandList->DrawIndexedInstanced(m_IndexCount, 1, 0, 0, 0);
	}
}
