#include "game/LlmDirector.h"

#include <algorithm>
#include <utility>
#include <vector>

#if __has_include(<llama.h>)
#include <llama.h>
#define GE_HAS_LLAMA 1
#else
#define GE_HAS_LLAMA 0
#endif

#if GE_HAS_LLAMA && defined(_WIN32)
#include <windows.h>
#endif

namespace ge::football
{
#if GE_HAS_LLAMA
	namespace
	{
		// llama.cpp's backends, once for the program (llama_backend_free when the last director goes:
		// there is one, the Game Manager's, so never in practice; the process ending frees it).
		void InitBackendOnce()
		{
			static std::once_flag once;
			std::call_once(once, []()
			{
				ggml_backend_load_all();
				llama_backend_init();
			});
		}

		/** The chat as the model was trained to see it (ChatML when the file has no template). */
		std::string ApplyTemplate(const llama_model* model, const std::string& system, const std::string& user)
		{
			const char* tmpl = llama_model_chat_template(model, nullptr);
			if (tmpl != nullptr)
			{
				const llama_chat_message messages[2] = { { "system", system.c_str() }, { "user", user.c_str() } };
				std::vector<char> buffer(system.size() + user.size() + 1024);
				int length = llama_chat_apply_template(tmpl, messages, 2, true, buffer.data(), (int32_t)buffer.size());
				if (length > (int)buffer.size())
				{
					buffer.resize((size_t)length + 1);
					length = llama_chat_apply_template(tmpl, messages, 2, true, buffer.data(), (int32_t)buffer.size());
				}
				if (length > 0)
				{
					return std::string(buffer.data(), (size_t)length);
				}
			}
			return "<|im_start|>system\n" + system + "<|im_end|>\n<|im_start|>user\n" + user + "<|im_end|>\n<|im_start|>assistant\n";
		}

		bool ShouldAbort(void* data)
		{
			return static_cast<std::atomic<bool>*>(data)->load();
		}

		/**
		 * llama.dll is delay-loaded (ScanPass.vcxproj), so the game starts without it; before the first
		 * call it is loaded by hand, and if it (or what it needs: ggml, the VC++ runtime) is missing the
		 * request fails instead of the program.
		 */
		bool CanLoadLibrary()
		{
#ifdef _WIN32
			static const bool loaded = LoadLibraryW(L"llama.dll") != nullptr;
			return loaded;
#else
			return true;
#endif
		}
	}
#endif

	LlmDirector::~LlmDirector()
	{
		Cancel();
		Join();
#if GE_HAS_LLAMA
		if (m_Model != nullptr)
		{
			llama_model_free(static_cast<llama_model*>(m_Model));
			m_Model = nullptr;
		}
#endif
	}

	bool LlmDirector::IsCompiledIn()
	{
		return GE_HAS_LLAMA != 0;
	}

	bool LlmDirector::Start(const std::string& modelPath, int threads, const std::string& system, const std::string& user, const std::string& grammar, int maxTokens)
	{
		{
			std::lock_guard<std::mutex> lock(m_Mutex);
			if (m_Status == Status::Running)
			{
				return false;
			}
			m_Status = Status::Running;
			m_Text.clear();
			m_Error.clear();
		}
		Join();	// the last one has finished: let its thread go
		m_Abort = false;
		m_Thread = std::thread(&LlmDirector::Run, this, modelPath, threads, system, user, grammar, maxTokens);
		return true;
	}

	LlmDirector::Status LlmDirector::Poll(std::string& outText, std::string& outError)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		const Status status = m_Status;
		if (status == Status::Done || status == Status::Failed)
		{
			outText = std::move(m_Text);
			outError = std::move(m_Error);
			m_Text.clear();
			m_Error.clear();
			m_Status = Status::Idle;
		}
		return status;
	}

	void LlmDirector::Cancel()
	{
		m_Abort = true;
	}

	void LlmDirector::Join()
	{
		if (m_Thread.joinable())
		{
			m_Thread.join();
		}
	}

	void LlmDirector::Finish(Status status, std::string text, std::string error)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_Status = status;
		m_Text = std::move(text);
		m_Error = std::move(error);
	}

	void LlmDirector::Run(std::string modelPath, int threads, std::string system, std::string user, std::string grammar, int maxTokens)
	{
#if GE_HAS_LLAMA
		if (!CanLoadLibrary())
		{
			Finish(Status::Failed, {}, "llama.dll (or a DLL it needs) is not next to the exe");
			return;
		}
		InitBackendOnce();

		// The model: loaded the first time (or when the path changes), then kept.
		if (m_Model != nullptr && m_ModelPath != modelPath)
		{
			llama_model_free(static_cast<llama_model*>(m_Model));
			m_Model = nullptr;
		}
		if (m_Model == nullptr)
		{
			llama_model_params modelParams = llama_model_default_params();
			modelParams.n_gpu_layers = 0;	// CPU only: the GPU is the grass's
			m_Model = llama_model_load_from_file(modelPath.c_str(), modelParams);
			m_ModelPath = modelPath;
			if (m_Model == nullptr)
			{
				Finish(Status::Failed, {}, "could not load the model " + modelPath);
				return;
			}
		}
		llama_model* model = static_cast<llama_model*>(m_Model);
		const llama_vocab* vocab = llama_model_get_vocab(model);

		// The prompt, as tokens.
		const std::string prompt = ApplyTemplate(model, system, user);
		const int needed = -llama_tokenize(vocab, prompt.c_str(), (int32_t)prompt.size(), nullptr, 0, true, true);
		if (needed <= 0)
		{
			Finish(Status::Failed, {}, "could not tokenize the prompt");
			return;
		}
		std::vector<llama_token> tokens((size_t)needed);
		if (llama_tokenize(vocab, prompt.c_str(), (int32_t)prompt.size(), tokens.data(), (int32_t)tokens.size(), true, true) < 0)
		{
			Finish(Status::Failed, {}, "could not tokenize the prompt");
			return;
		}

		// A fresh context each request (nothing carried over between batches).
		llama_context_params contextParams = llama_context_default_params();
		contextParams.n_ctx = (uint32_t)(tokens.size() + (size_t)maxTokens + 64);
		contextParams.n_batch = 512;
		contextParams.n_threads = threads > 0 ? threads : 2;
		contextParams.n_threads_batch = contextParams.n_threads;
		contextParams.abort_callback = ShouldAbort;
		contextParams.abort_callback_data = &m_Abort;
		llama_context* context = llama_init_from_model(model, contextParams);
		if (context == nullptr)
		{
			Finish(Status::Failed, {}, "could not make a context");
			return;
		}

		// The answer is held to the grammar (only the allowed JSON can come out), nearly greedy.
		llama_sampler* sampler = llama_sampler_chain_init(llama_sampler_chain_default_params());
		llama_sampler* grammarSampler = grammar.empty() ? nullptr : llama_sampler_init_grammar(vocab, grammar.c_str(), "root");
		if (!grammar.empty() && grammarSampler == nullptr)
		{
			llama_sampler_free(sampler);
			llama_free(context);
			Finish(Status::Failed, {}, "the grammar did not parse");
			return;
		}
		if (grammarSampler != nullptr)
		{
			llama_sampler_chain_add(sampler, grammarSampler);
		}
		llama_sampler_chain_add(sampler, llama_sampler_init_temp(0.2f));
		llama_sampler_chain_add(sampler, llama_sampler_init_dist(LLAMA_DEFAULT_SEED));

		std::string answer;
		std::string error;
		// The prompt, in pieces no bigger than a batch.
		for (size_t at = 0; at < tokens.size() && error.empty(); at += contextParams.n_batch)
		{
			const int count = (int)std::min<size_t>(contextParams.n_batch, tokens.size() - at);
			if (m_Abort || llama_decode(context, llama_batch_get_one(tokens.data() + at, count)) != 0)
			{
				error = m_Abort ? "cancelled" : "could not read the prompt";
			}
		}
		// The answer, a token at a time.
		for (int produced = 0; error.empty() && produced < maxTokens; ++produced)
		{
			if (m_Abort)
			{
				error = "cancelled";
				break;
			}
			llama_token token = llama_sampler_sample(sampler, context, -1);
			if (llama_vocab_is_eog(vocab, token))
			{
				break;
			}
			char piece[256];
			const int length = llama_token_to_piece(vocab, token, piece, (int32_t)sizeof(piece), 0, false);
			if (length > 0)
			{
				answer.append(piece, (size_t)length);
			}
			if (llama_decode(context, llama_batch_get_one(&token, 1)) != 0)
			{
				error = m_Abort ? "cancelled" : "could not go on";
			}
		}

		llama_sampler_free(sampler);
		llama_free(context);
		if (!error.empty())
		{
			Finish(Status::Failed, std::move(answer), error);
			return;
		}
		Finish(Status::Done, std::move(answer), {});
#else
		(void)modelPath;
		(void)threads;
		(void)system;
		(void)user;
		(void)grammar;
		(void)maxTokens;
		Finish(Status::Failed, {}, "built without llama.cpp");
#endif
	}
}
