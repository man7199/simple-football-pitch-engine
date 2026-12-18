#pragma once

#include "gpu/D3D12Helpers.h"
#include "render/SkinnedMeshData.h"

#include <cstdint>
#include <string>

namespace ge
{
	class GpuDevice;

	/** A skinned mesh in GPU memory, uploaded once. The bones are set per draw (SkinnedPart). */
	class SkinnedMesh
	{
	public:
		void Create(GpuDevice& device, const SkinnedMeshData& data, const std::wstring& debugName);
		void Draw(ID3D12GraphicsCommandList* commandList) const;
		uint32_t GetTriangleCount() const { return m_IndexCount / 3; }

	private:
		ComPtr<ID3D12Resource> m_VertexBuffer;
		ComPtr<ID3D12Resource> m_IndexBuffer;
		D3D12_VERTEX_BUFFER_VIEW m_VertexView = {};
		D3D12_INDEX_BUFFER_VIEW m_IndexView = {};
		uint32_t m_IndexCount = 0;
	};
}
