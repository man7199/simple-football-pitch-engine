#include "gpu/DescriptorHeap.h"

#include "core/Log.h"

namespace ge
{
	void DescriptorHeap::Initialize(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT capacity, bool shaderVisible, const wchar_t* debugName)
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc = {};
		desc.Type = type;
		desc.NumDescriptors = capacity;
		desc.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		GE_CHECK_HR(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_Heap)));
		m_Heap->SetName(debugName);

		m_DescriptorSize = device->GetDescriptorHandleIncrementSize(type);
		m_CpuStart = m_Heap->GetCPUDescriptorHandleForHeapStart();
		m_GpuStart = shaderVisible ? m_Heap->GetGPUDescriptorHandleForHeapStart() : D3D12_GPU_DESCRIPTOR_HANDLE{};
		m_Capacity = capacity;
		m_Used = 0;
		m_ShaderVisible = shaderVisible;
	}

	void DescriptorHeap::Shutdown()
	{
		m_Heap.Reset();
		m_Capacity = 0;
		m_Used = 0;
	}

	DescriptorHandle DescriptorHeap::Allocate(UINT count)
	{
		GE_ASSERT(m_Used + count <= m_Capacity, "Descriptor heap is full: raise its capacity in GpuDevice::Initialize");
		const DescriptorHandle handle = GetHandle(m_Used);
		m_Used += count;
		return handle;
	}

	DescriptorHandle DescriptorHeap::GetHandle(UINT index) const
	{
		DescriptorHandle handle;
		handle.Index = index;
		handle.Cpu.ptr = m_CpuStart.ptr + (SIZE_T)index * m_DescriptorSize;
		if (m_ShaderVisible)
		{
			handle.Gpu.ptr = m_GpuStart.ptr + (UINT64)index * m_DescriptorSize;
		}
		return handle;
	}
}
