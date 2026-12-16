#include "gpu/UploadAllocator.h"

#include "core/Log.h"

namespace ge
{
	void UploadAllocator::Initialize(ID3D12Device* device, UINT64 bytesPerFrame, UINT framesInFlight)
	{
		m_BytesPerFrame = gpu::AlignUp(bytesPerFrame, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);

		const D3D12_HEAP_PROPERTIES heap = gpu::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const D3D12_RESOURCE_DESC desc = gpu::BufferDesc(m_BytesPerFrame * framesInFlight);
		// Upload heap resources must be created in, and stay in, the GENERIC_READ state.
		GE_CHECK_HR(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_Buffer)));
		m_Buffer->SetName(L"UploadAllocator");

		// Mapped once and never unmapped: allowed for upload heaps, and it saves a call every frame.
		// The empty read range says the CPU will not read from it.
		const D3D12_RANGE noRead = { 0, 0 };
		GE_CHECK_HR(m_Buffer->Map(0, &noRead, reinterpret_cast<void**>(&m_MappedStart)));
	}

	void UploadAllocator::Shutdown()
	{
		if (m_Buffer)
		{
			m_Buffer->Unmap(0, nullptr);
		}
		m_Buffer.Reset();
		m_MappedStart = nullptr;
	}

	void UploadAllocator::BeginFrame(UINT frameIndex)
	{
		m_FrameStart = (UINT64)frameIndex * m_BytesPerFrame;
		m_FrameUsed = 0;
	}

	UploadAllocator::Allocation UploadAllocator::Allocate(UINT64 sizeInBytes, UINT64 alignment)
	{
		const UINT64 offsetInFrame = gpu::AlignUp(m_FrameUsed, alignment);
		GE_ASSERT(offsetInFrame + sizeInBytes <= m_BytesPerFrame, "UploadAllocator ran out of space this frame: raise bytesPerFrame in GpuDevice::Initialize");
		m_FrameUsed = offsetInFrame + sizeInBytes;

		Allocation allocation;
		allocation.Offset = m_FrameStart + offsetInFrame;
		allocation.Cpu = m_MappedStart + allocation.Offset;
		allocation.Gpu = m_Buffer->GetGPUVirtualAddress() + allocation.Offset;
		allocation.Resource = m_Buffer.Get();
		return allocation;
	}
}
