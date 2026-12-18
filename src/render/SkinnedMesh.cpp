#include "render/SkinnedMesh.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"

namespace ge
{
	void SkinnedMesh::Create(GpuDevice& device, const SkinnedMeshData& data, const std::wstring& debugName)
	{
		GE_ASSERT(!data.Vertices.empty() && !data.Indices.empty(), "Empty skinned mesh");

		const UINT64 vertexBytes = sizeof(SkinnedVertex) * data.Vertices.size();
		const UINT64 indexBytes = sizeof(uint32_t) * data.Indices.size();

		m_VertexBuffer = device.CreateBuffer(vertexBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON, (debugName + L".Vertices").c_str());
		m_IndexBuffer = device.CreateBuffer(indexBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON, (debugName + L".Indices").c_str());
		device.UploadBuffer(m_VertexBuffer.Get(), data.Vertices.data(), vertexBytes, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
		device.UploadBuffer(m_IndexBuffer.Get(), data.Indices.data(), indexBytes, D3D12_RESOURCE_STATE_INDEX_BUFFER);

		m_VertexView.BufferLocation = m_VertexBuffer->GetGPUVirtualAddress();
		m_VertexView.SizeInBytes = (UINT)vertexBytes;
		m_VertexView.StrideInBytes = sizeof(SkinnedVertex);

		m_IndexView.BufferLocation = m_IndexBuffer->GetGPUVirtualAddress();
		m_IndexView.SizeInBytes = (UINT)indexBytes;
		m_IndexView.Format = DXGI_FORMAT_R32_UINT;

		m_IndexCount = (uint32_t)data.Indices.size();
	}

	void SkinnedMesh::Draw(ID3D12GraphicsCommandList* commandList) const
	{
		commandList->IASetVertexBuffers(0, 1, &m_VertexView);
		commandList->IASetIndexBuffer(&m_IndexView);
		commandList->DrawIndexedInstanced(m_IndexCount, 1, 0, 0, 0);
	}
}
