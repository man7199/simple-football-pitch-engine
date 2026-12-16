#include "core/JobSystem.h"

#include <algorithm>
#include <chrono>

namespace ge
{
	JobSystem* JobSystem::s_Global = nullptr;

	namespace
	{
		thread_local uint32_t t_ThreadIndex = 0;

		int64_t NowTicks()
		{
			return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}
	}

	uint32_t JobSystem::GetThreadIndex()
	{
		return t_ThreadIndex;
	}

	void JobSystem::Initialize(uint32_t workerCount)
	{
		Shutdown();
		if (workerCount == 0)
		{
			const uint32_t cores = std::max(std::thread::hardware_concurrency(), 2u);
			workerCount = cores - 1;	// the main thread is the other one
		}
		workerCount = std::clamp(workerCount, 1u, kMaxWorkers);

		m_Stopping = false;
		m_FrameStartTicks = NowTicks();
		for (uint32_t i = 0; i < workerCount; ++i)
		{
			m_Workers.emplace_back(&JobSystem::WorkerLoop, this, i + 1);
		}
	}

	void JobSystem::Shutdown()
	{
		{
			std::lock_guard<std::mutex> lock(m_QueueMutex);
			m_Stopping = true;
		}
		m_QueueSignal.notify_all();
		for (std::thread& worker : m_Workers)
		{
			worker.join();
		}
		m_Workers.clear();
		// Anything still queued runs now, so no counter is left waiting forever.
		while (TryRunOne())
		{
		}
	}

	void JobSystem::Run(const char* label, std::function<void()> job, Counter& counter)
	{
		counter.Pending.fetch_add(1);
		{
			std::lock_guard<std::mutex> lock(m_QueueMutex);
			m_Queue.push_back({ label, std::move(job), &counter });
		}
		m_QueueSignal.notify_one();
	}

	void JobSystem::Wait(Counter& counter)
	{
		// Help instead of sleeping: the waiting thread is one more worker.
		while (counter.Pending.load() > 0)
		{
			if (!TryRunOne())
			{
				// Our jobs are running on workers right now; give them the core.
				std::this_thread::yield();
			}
		}
	}

	void JobSystem::ParallelFor(const char* label, uint32_t count, uint32_t batchSize, const std::function<void(uint32_t begin, uint32_t end)>& body)
	{
		if (count == 0)
		{
			return;
		}
		batchSize = std::max(batchSize, 1u);
		Counter counter;
		for (uint32_t begin = 0; begin < count; begin += batchSize)
		{
			const uint32_t end = std::min(begin + batchSize, count);
			Run(label, [&body, begin, end]() { body(begin, end); }, counter);
		}
		Wait(counter);	// body and counter live on this stack until here
	}

	void JobSystem::BeginFrame()
	{
		std::lock_guard<std::mutex> lock(m_SamplesMutex);
		m_LastFrameSamples.swap(m_FrameSamples);
		m_FrameSamples.clear();
		m_FrameStartTicks = NowTicks();
	}

	void JobSystem::WorkerLoop(uint32_t index)
	{
		t_ThreadIndex = index;
		for (;;)
		{
			Job job;
			{
				std::unique_lock<std::mutex> lock(m_QueueMutex);
				m_QueueSignal.wait(lock, [this]() { return m_Stopping || !m_Queue.empty(); });
				if (m_Queue.empty())
				{
					return;	// stopping, and nothing left to do
				}
				job = std::move(m_Queue.front());
				m_Queue.pop_front();
			}
			Execute(job);
		}
	}

	bool JobSystem::TryRunOne()
	{
		Job job;
		{
			std::lock_guard<std::mutex> lock(m_QueueMutex);
			if (m_Queue.empty())
			{
				return false;
			}
			job = std::move(m_Queue.front());
			m_Queue.pop_front();
		}
		Execute(job);
		return true;
	}

	void JobSystem::Execute(Job& job)
	{
		const int64_t start = NowTicks();
		job.Work();
		const int64_t end = NowTicks();
		{
			std::lock_guard<std::mutex> lock(m_SamplesMutex);
			if (m_FrameSamples.size() < 4096)
			{
				m_FrameSamples.push_back({ job.Label, t_ThreadIndex, (float)(start - m_FrameStartTicks) / 1000.f, (float)(end - m_FrameStartTicks) / 1000.f });
			}
		}
		m_JobsRun.fetch_add(1);
		// Last: once this reaches zero the waiter may return and destroy whatever the job used.
		job.Done->Pending.fetch_sub(1);
	}
}
