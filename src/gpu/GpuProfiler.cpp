#include "gpu/GpuProfiler.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"

#include <cstring>

namespace ge
{
	static_assert(GpuDevice::kFramesInFlight == 2, "GpuProfiler keeps one set of scopes per frame in flight");

	// Two timestamps per scope, kMaxScopes scopes, one block per frame in flight.
	static constexpr UINT kQueriesPerFrame = GpuProfiler::kMaxScopes * 2;

	void GpuProfiler::Initialize(GpuDevice& device)
	{
		ID3D12Device* d3d = device.GetDevice();

		D3D12_QUERY_HEAP_DESC heapDesc = {};
		heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		heapDesc.Count = kQueriesPerFrame * GpuDevice::kFramesInFlight;
		GE_CHECK_HR(d3d->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&m_QueryHeap)));
		m_QueryHeap->SetName(L"GpuProfiler.Queries");

		// READBACK memory: the GPU writes, the CPU reads. Readback resources always stay in COPY_DEST.
		const D3D12_HEAP_PROPERTIES heap = gpu::HeapProperties(D3D12_HEAP_TYPE_READBACK);
		const D3D12_RESOURCE_DESC desc = gpu::BufferDesc(sizeof(UINT64) * heapDesc.Count);
		GE_CHECK_HR(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_Readback)));
		m_Readback->SetName(L"GpuProfiler.Readback");

		m_TicksToMilliseconds = 1000.0 / (double)device.GetTimestampFrequency();
	}

	void GpuProfiler::Shutdown()
	{
		m_Readback.Reset();
		m_QueryHeap.Reset();
	}

	void GpuProfiler::BeginFrame(ID3D12GraphicsCommandList* commandList, UINT frameIndex)
	{
		(void)commandList;
		m_FrameIndex = frameIndex;
		FrameScopes& frame = m_Frames[frameIndex];
		m_LastFrame.clear();

		if (frame.Count == 0)
		{
			return;
		}

		// The GPU finished this slot's previous frame (GpuDevice::BeginFrame waited on its fence), so its
		// timestamps are in the readback buffer now. Map only that part; Map makes the GPU's writes
		// visible to the CPU.
		const SIZE_T firstByte = (SIZE_T)frameIndex * kQueriesPerFrame * sizeof(UINT64);
		const D3D12_RANGE readRange = { firstByte, firstByte + (SIZE_T)frame.Count * 2 * sizeof(UINT64) };
		void* mapped = nullptr;
		if (FAILED(m_Readback->Map(0, &readRange, &mapped)))
		{
			return;
		}
		const UINT64* timestamps = reinterpret_cast<const UINT64*>(static_cast<const unsigned char*>(mapped) + firstByte);
		for (UINT scope = 0; scope < frame.Count; ++scope)
		{
			const UINT64 begin = timestamps[scope * 2];
			const UINT64 end = timestamps[scope * 2 + 1];
			const float milliseconds = (end > begin) ? (float)((double)(end - begin) * m_TicksToMilliseconds) : 0.f;
			m_LastFrame.push_back({ frame.Names[scope], milliseconds });

			// Find or add the scope by name, then smooth: GPU times jump around from frame to frame.
			Result* result = nullptr;
			for (Result& existing : m_Smoothed)
			{
				if (existing.Name == frame.Names[scope])
				{
					result = &existing;
					break;
				}
			}
			if (result == nullptr)
			{
				m_Smoothed.push_back({ frame.Names[scope], milliseconds });
				continue;
			}
			result->Milliseconds += (milliseconds - result->Milliseconds) * 0.1f;
		}

		const D3D12_RANGE noWrite = { 0, 0 };
		m_Readback->Unmap(0, &noWrite);

		frame.Names.clear();
		frame.Count = 0;
	}

	int GpuProfiler::Begin(ID3D12GraphicsCommandList* commandList, const char* name)
	{
		FrameScopes& frame = m_Frames[m_FrameIndex];
		if (frame.Count >= kMaxScopes)
		{
			return -1;
		}
		const int scope = (int)frame.Count++;
		frame.Names.emplace_back(name);
		commandList->EndQuery(m_QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_FrameIndex * kQueriesPerFrame + (UINT)scope * 2);
		return scope;
	}

	void GpuProfiler::End(ID3D12GraphicsCommandList* commandList, int scope)
	{
		if (scope < 0)
		{
			return;
		}
		commandList->EndQuery(m_QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_FrameIndex * kQueriesPerFrame + (UINT)scope * 2 + 1);
	}

	void GpuProfiler::EndFrame(ID3D12GraphicsCommandList* commandList)
	{
		const FrameScopes& frame = m_Frames[m_FrameIndex];
		if (frame.Count == 0)
		{
			return;
		}
		const UINT first = m_FrameIndex * kQueriesPerFrame;
		commandList->ResolveQueryData(m_QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first, frame.Count * 2,
			m_Readback.Get(), (UINT64)first * sizeof(UINT64));
	}

	float GpuProfiler::GetMilliseconds(const char* name) const
	{
		for (const Result& result : m_Smoothed)
		{
			if (result.Name == name)
			{
				return result.Milliseconds;
			}
		}
		return 0.f;
	}
}
