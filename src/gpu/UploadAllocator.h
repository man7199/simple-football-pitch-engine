#pragma once

#include "gpu/D3D12Helpers.h"

#include <cstring>

namespace ge
{
	/**
	 * Memory for data the CPU writes fresh every frame: constant buffers (camera matrices, settings),
	 * small lists like the interactors.
	 *
	 * One big buffer in UPLOAD memory, kept mapped so the CPU can write into it directly. It is split
	 * into one region per frame in flight. Each frame hands out pieces of its own region from front to
	 * back ("linear allocator"); when the frame comes round again, the GPU has finished with it (the
	 * device waited on that frame's fence), so the region simply starts from the front again.
	 *
	 *   const auto address = upload.PushConstants(cameraConstants);
	 *   commandList->SetGraphicsRootConstantBufferView(0, address);
	 */
	class UploadAllocator
	{
	public:
		struct Allocation
		{
			void* Cpu = nullptr;						// write here
			D3D12_GPU_VIRTUAL_ADDRESS Gpu = 0;			// give this to the GPU
			ID3D12Resource* Resource = nullptr;
			UINT64 Offset = 0;							// from the start of Resource (for copies)
		};

		void Initialize(ID3D12Device* device, UINT64 bytesPerFrame, UINT framesInFlight);
		void Shutdown();

		/** Starts the region of this frame slot again from the front. */
		void BeginFrame(UINT frameIndex);

		/** Constant buffers must start at a multiple of 256 bytes, hence the default alignment. */
		Allocation Allocate(UINT64 sizeInBytes, UINT64 alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);

		/** Copies a struct into this frame's memory and returns its GPU address, ready for a root CBV. */
		template <typename T>
		D3D12_GPU_VIRTUAL_ADDRESS PushConstants(const T& data)
		{
			const Allocation allocation = Allocate(sizeof(T));
			std::memcpy(allocation.Cpu, &data, sizeof(T));
			return allocation.Gpu;
		}

	private:
		ComPtr<ID3D12Resource> m_Buffer;
		unsigned char* m_MappedStart = nullptr;
		UINT64 m_BytesPerFrame = 0;
		UINT64 m_FrameStart = 0;	// start of the current frame's region
		UINT64 m_FrameUsed = 0;		// bytes used in it so far
	};
}
