#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace ge
{
	/**
	 * Runs small pieces of work (jobs) on a few worker threads, so independent work in a frame happens
	 * at the same time on several cores instead of one after another.
	 *
	 * The model is the one most game engines use:
	 *   - A fixed set of workers, started once (one per core, leaving one for the main thread). Threads
	 *     are never created per job: making a thread costs far more than a typical job.
	 *   - Jobs are queued; idle workers take the next one.
	 *   - A Counter tracks a group of jobs: it counts up when one is queued and down when it finishes.
	 *     Wait(counter) returns when it reaches zero. While waiting, the calling thread runs queued jobs
	 *     itself instead of sleeping, so the main thread is a worker too and waiting can never deadlock
	 *     (even with no workers at all, everything still runs, just on the caller).
	 *
	 * Rule for jobs: a job may read anything that nobody writes while the jobs run, and may write only
	 * data that no other job touches (its own agent, its own slot of an output array). Then the result
	 * is the same whatever order the jobs run in, and the same as running them one after another.
	 *
	 * Timing: every job's start and end are recorded per thread for the last frame, which the editor's
	 * Jobs panel draws as a timeline (one row per thread).
	 */
	class JobSystem
	{
	public:
		/** A group of jobs to wait for. */
		struct Counter
		{
			std::atomic<int> Pending{ 0 };
		};

		/** One job's run, for the timeline. Times in ms since the frame began. */
		struct Sample
		{
			const char* Label = "";
			uint32_t Thread = 0;		// 0 = the main thread, 1.. = workers
			float StartMs = 0.f;
			float EndMs = 0.f;
		};

		JobSystem() = default;
		JobSystem(const JobSystem&) = delete;
		JobSystem& operator=(const JobSystem&) = delete;
		~JobSystem() { Shutdown(); }

		/** workerCount 0: one per core minus the main thread, at least 1 and at most kMaxWorkers. */
		void Initialize(uint32_t workerCount = 0);
		void Shutdown();
		uint32_t GetWorkerCount() const { return (uint32_t)m_Workers.size(); }
		static constexpr uint32_t kMaxWorkers = 8;

		/** Queues a job. label must stay valid (a string literal). */
		void Run(const char* label, std::function<void()> job, Counter& counter);
		/** Returns when every job of the counter has finished; runs queued jobs meanwhile. */
		void Wait(Counter& counter);

		/**
		 * Calls body(begin, end) over [0, count) in batches of batchSize, spread over the workers and the
		 * calling thread, and returns when all are done.
		 */
		void ParallelFor(const char* label, uint32_t count, uint32_t batchSize, const std::function<void(uint32_t begin, uint32_t end)>& body);

		/** Call once per frame, when no jobs are running: keeps the last frame's timeline, starts a new one. */
		void BeginFrame();
		const std::vector<Sample>& GetLastFrameSamples() const { return m_LastFrameSamples; }
		uint64_t GetJobsRun() const { return m_JobsRun.load(); }

		/**
		 * The engine's job system, for code without a way to be handed one (components). Null when none
		 * was set: callers then run their work directly (the tests do that).
		 */
		static JobSystem* Get() { return s_Global; }
		static void SetGlobal(JobSystem* jobs) { s_Global = jobs; }

		/** 0 on the main thread (or any thread that is not a worker), 1.. on workers. */
		static uint32_t GetThreadIndex();

	private:
		struct Job
		{
			const char* Label;
			std::function<void()> Work;
			Counter* Done;
		};

		void WorkerLoop(uint32_t index);
		bool TryRunOne();
		void Execute(Job& job);

		std::vector<std::thread> m_Workers;
		std::deque<Job> m_Queue;
		std::mutex m_QueueMutex;
		std::condition_variable m_QueueSignal;
		bool m_Stopping = false;

		std::mutex m_SamplesMutex;
		std::vector<Sample> m_FrameSamples;
		std::vector<Sample> m_LastFrameSamples;
		int64_t m_FrameStartTicks = 0;
		std::atomic<uint64_t> m_JobsRun{ 0 };

		static JobSystem* s_Global;
	};
}
