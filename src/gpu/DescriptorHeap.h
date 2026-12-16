#pragma once

#include "gpu/D3D12Helpers.h"

namespace ge
{
	/** One slot (or a run of slots) in a descriptor heap. */
	struct DescriptorHandle
	{
		D3D12_CPU_DESCRIPTOR_HANDLE Cpu = {};	// used to create the view (CreateShaderResourceView, ...)
		D3D12_GPU_DESCRIPTOR_HANDLE Gpu = {};	// used to bind it (SetGraphicsRootDescriptorTable, ...); only for shader-visible heaps
		UINT Index = UINT(-1);					// position in the heap, for bindless indexing later

		bool IsValid() const { return Index != UINT(-1); }
	};

	/**
	 * A descriptor is the GPU's small "pointer plus format" record for a resource view: shaders never
	 * see a resource directly, only a descriptor that describes how to read or write it. Descriptors live
	 * in heaps. This class hands out slots from one heap in order and never takes them back, which is
	 * enough for resources that live as long as the program (everything in this engine so far).
	 *
	 * Heap types used: RTV (render targets), DSV (depth buffers), and one shader-visible CBV_SRV_UAV heap
	 * that every shader reads its textures and buffers from.
	 */
	class DescriptorHeap
	{
	public:
		void Initialize(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT capacity, bool shaderVisible, const wchar_t* debugName);
		void Shutdown();

		/** Reserves count consecutive slots and returns the first one. */
		DescriptorHandle Allocate(UINT count = 1);

		/** The handle of slot index (for walking through a run returned by Allocate). */
		DescriptorHandle GetHandle(UINT index) const;

		ID3D12DescriptorHeap* GetHeap() const { return m_Heap.Get(); }
		UINT GetDescriptorSize() const { return m_DescriptorSize; }
		UINT GetUsed() const { return m_Used; }
		UINT GetCapacity() const { return m_Capacity; }

	private:
		ComPtr<ID3D12DescriptorHeap> m_Heap;
		D3D12_CPU_DESCRIPTOR_HANDLE m_CpuStart = {};
		D3D12_GPU_DESCRIPTOR_HANDLE m_GpuStart = {};
		UINT m_DescriptorSize = 0;	// bytes between two slots; differs per GPU and heap type
		UINT m_Capacity = 0;
		UINT m_Used = 0;
		bool m_ShaderVisible = false;
	};
}
