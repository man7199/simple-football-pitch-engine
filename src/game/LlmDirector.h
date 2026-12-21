#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace ge::football
{
	/**
	 * A local language model on a thread of its own (llama.cpp, CPU only, so it never takes the GPU
	 * from the grass): one request at a time, the answer collected with Poll. The model is loaded on
	 * the first request (from a GGUF file) and kept until this goes away.
	 *
	 * Built without llama.cpp (no <llama.h>: take "llama-cpp" out of vcpkg.json), IsCompiledIn is
	 * false and every request fails at once, so the director falls back to its rules.
	 */
	class LlmDirector
	{
	public:
		enum class Status
		{
			Idle,
			Running,
			Done,		// Poll hands over the text once, then Idle
			Failed		// ... the error once, then Idle
		};

		LlmDirector() = default;
		~LlmDirector();
		LlmDirector(const LlmDirector&) = delete;
		LlmDirector& operator=(const LlmDirector&) = delete;

		static bool IsCompiledIn();

		/**
		 * Starts a request: the system and user messages through the model's chat template, the
		 * answer held to the GBNF grammar, at most maxTokens. False (and nothing started) while one
		 * is running.
		 */
		bool Start(const std::string& modelPath, int threads, const std::string& system, const std::string& user, const std::string& grammar, int maxTokens);

		/** The request's state; Done and Failed hand over the text or the error, once. */
		Status Poll(std::string& outText, std::string& outError);

		/** Asks a running request to stop (it ends as Failed, soon). */
		void Cancel();

	private:
		void Run(std::string modelPath, int threads, std::string system, std::string user, std::string grammar, int maxTokens);
		void Finish(Status status, std::string text, std::string error);
		void Join();

		std::thread m_Thread;
		std::mutex m_Mutex;
		Status m_Status = Status::Idle;
		std::string m_Text;
		std::string m_Error;
		std::atomic<bool> m_Abort{ false };
		// The loaded model (llama_model*), its path; only the worker thread touches them while running.
		void* m_Model = nullptr;
		std::string m_ModelPath;
	};
}
