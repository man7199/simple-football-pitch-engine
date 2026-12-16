#pragma once

#include "gpu/D3D12Helpers.h"

#include <string>
#include <vector>

namespace ge
{
	class GpuDevice;

	/**
	 * Measures how long parts of a frame take on the GPU, with timestamp queries.
	 *
	 *   const int scope = profiler.Begin(commandList, "Grass.Generate");
	 *   ... record work ...
	 *   profiler.End(commandList, scope);
	 *
	 * A timestamp query writes the GPU's clock into a query heap when the GPU reaches it. At the end of
	 * the frame the values are copied (ResolveQueryData) into a readback buffer the CPU can read. The CPU
	 * only reads them kFramesInFlight frames later, when the frame's fence says the GPU is done, so
	 * measuring never makes the CPU wait for the GPU.
	 *
	 * The results are the GPU time between the two timestamps: what the GPU spent on that part of the
	 * frame, not the CPU time to record it.
	 */
	class GpuProfiler
	{
	public:
		static constexpr UINT kMaxScopes = 32;

		struct Result
		{
			std::string Name;
			float Milliseconds = 0.f;
		};

		void Initialize(GpuDevice& device);
		void Shutdown();

		/** Call right after GpuDevice::BeginFrame: reads back the results of the frame that last used this slot. */
		void BeginFrame(ID3D12GraphicsCommandList* commandList, UINT frameIndex);

		/** Starts a named scope; returns its id for End. Scopes may nest. */
		int Begin(ID3D12GraphicsCommandList* commandList, const char* name);
		void End(ID3D12GraphicsCommandList* commandList, int scope);

		/** Call before GpuDevice::EndFrame: copies this frame's timestamps to the readback buffer. */
		void EndFrame(ID3D12GraphicsCommandList* commandList);

		/** The newest complete results (a couple of frames old), smoothed over a few frames. */
		const std::vector<Result>& GetResults() const { return m_Smoothed; }

		/** Smoothed time of one named scope, or 0 if it is not there. */
		float GetMilliseconds(const char* name) const;

		/**
		 * The newest complete frame's times, not smoothed (the benchmark averages them itself). Empty when
		 * BeginFrame found no new results. The frame they belong to is kFramesInFlight frames old.
		 */
		const std::vector<Result>& GetLastFrame() const { return m_LastFrame; }

	private:
		struct FrameScopes
		{
			std::vector<std::string> Names;
			UINT Count = 0;
		};

		ComPtr<ID3D12QueryHeap> m_QueryHeap;
		ComPtr<ID3D12Resource> m_Readback;
		double m_TicksToMilliseconds = 0.0;

		FrameScopes m_Frames[2];
		UINT m_FrameIndex = 0;

		std::vector<Result> m_Smoothed;
		std::vector<Result> m_LastFrame;
	};

	/** Begin/End around a C++ scope. */
	class GpuProfileScope
	{
	public:
		GpuProfileScope(GpuProfiler& profiler, ID3D12GraphicsCommandList* commandList, const char* name)
			: m_Profiler(profiler), m_CommandList(commandList), m_Scope(profiler.Begin(commandList, name)) {}
		~GpuProfileScope() { m_Profiler.End(m_CommandList, m_Scope); }

		GpuProfileScope(const GpuProfileScope&) = delete;
		GpuProfileScope& operator=(const GpuProfileScope&) = delete;

	private:
		GpuProfiler& m_Profiler;
		ID3D12GraphicsCommandList* m_CommandList;
		int m_Scope;
	};
}
