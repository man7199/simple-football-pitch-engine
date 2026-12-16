#include "audio/SoundBank.h"

#include "audio/Synth.h"
#include "core/JobSystem.h"
#include "core/Log.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace ge
{
	namespace
	{
		// ---- WAV reading ----

		uint32_t ReadU32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
		uint16_t ReadU16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

		/** One sample of any supported format as -1..1. */
		float ReadSample(const uint8_t* p, uint16_t bits, bool isFloat)
		{
			if (isFloat)
			{
				float value;
				std::memcpy(&value, p, sizeof(value));
				return value;
			}
			switch (bits)
			{
			case 8: return ((float)p[0] - 128.f) / 128.f;
			case 16: return (float)(int16_t)ReadU16(p) / 32768.f;
			case 24: return (float)((int32_t)(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24)) >> 8) / 8388608.f;
			case 32: return (float)(int32_t)ReadU32(p) / 2147483648.f;
			default: return 0.f;
			}
		}
	}

	void SoundBank::Load(const std::string& folder, std::vector<SoundDesc> sounds, JobSystem* jobs)
	{
		m_Descs = std::move(sounds);
		m_Clips.assign(m_Descs.size(), SoundClip());

		// Each sound on its own: from its file, or else made by its recipe. Independent, so in parallel;
		// every job writes only its own clip and its own error text.
		std::vector<std::string> errors(m_Descs.size());
		auto loadOne = [this, &folder, &errors](uint32_t i)
		{
			SoundClip& clip = m_Clips[i];
			const std::string path = folder + m_Descs[i].FileName + ".wav";
			if (std::ifstream(path, std::ios::binary).good() && LoadWav(path, clip.Samples, errors[i]) && !clip.Samples.empty())
			{
				clip.FromFile = true;
				return;
			}
			if (!errors[i].empty())
			{
				errors[i] = path + ": " + errors[i];
			}
			clip.Samples = m_Descs[i].Generate ? synth::ToPcm16(m_Descs[i].Generate()) : std::vector<int16_t>();
			clip.FromFile = false;
		};
		if (jobs != nullptr)
		{
			jobs->ParallelFor("Load sounds", (uint32_t)m_Descs.size(), 1, [&loadOne](uint32_t begin, uint32_t end)
			{
				for (uint32_t i = begin; i < end; ++i)
				{
					loadOne(i);
				}
			});
		}
		else
		{
			for (uint32_t i = 0; i < (uint32_t)m_Descs.size(); ++i)
			{
				loadOne(i);
			}
		}

		// Logging from the main thread only, in order.
		int fromFiles = 0;
		for (size_t i = 0; i < m_Descs.size(); ++i)
		{
			fromFiles += m_Clips[i].FromFile ? 1 : 0;
			if (!errors[i].empty())
			{
				GE_LOG("Sound %s; using the built-in one", errors[i].c_str());
			}
		}
		GE_LOG("Sounds: %d from %s, %d built-in", fromFiles, folder.c_str(), (int)m_Descs.size() - fromFiles);
	}

	// ---------------------------------------------------------------------------------------------
	// WAV files
	// ---------------------------------------------------------------------------------------------

	bool SoundBank::LoadWav(const std::string& path, std::vector<int16_t>& outSamples, std::string& error)
	{
		std::ifstream file(path, std::ios::binary);
		const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
		{
			error = "not a RIFF WAVE file";
			return false;
		}

		// Walk the chunks: "fmt " says how the samples are stored, "data" holds them. Others are skipped.
		uint16_t formatTag = 0;
		uint16_t channels = 0;
		uint32_t rate = 0;
		uint16_t bits = 0;
		const uint8_t* data = nullptr;
		size_t dataSize = 0;
		size_t offset = 12;
		while (offset + 8 <= bytes.size())
		{
			const uint8_t* chunk = bytes.data() + offset;
			const size_t size = ReadU32(chunk + 4);
			const size_t available = std::min(size, bytes.size() - offset - 8);
			if (std::memcmp(chunk, "fmt ", 4) == 0 && available >= 16)
			{
				formatTag = ReadU16(chunk + 8);
				channels = ReadU16(chunk + 10);
				rate = ReadU32(chunk + 12);
				bits = ReadU16(chunk + 22);
				// WAVE_FORMAT_EXTENSIBLE keeps the real format in the first two bytes of its SubFormat GUID.
				if (formatTag == 0xFFFE && available >= 26)
				{
					formatTag = ReadU16(chunk + 8 + 24);
				}
			}
			else if (std::memcmp(chunk, "data", 4) == 0)
			{
				data = chunk + 8;
				dataSize = available;
			}
			offset += 8 + size + (size & 1);	// chunks are padded to an even size
		}

		const bool isFloat = formatTag == 3 && bits == 32;
		const bool isPcm = formatTag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
		if (!isFloat && !isPcm)
		{
			error = "unsupported format (tag " + std::to_string(formatTag) + ", " + std::to_string(bits) + " bits)";
			return false;
		}
		if (data == nullptr || channels == 0 || rate == 0)
		{
			error = "no data";
			return false;
		}

		// Mix down to mono.
		const size_t frameBytes = (size_t)channels * (bits / 8);
		const size_t frames = dataSize / frameBytes;
		std::vector<float> mono(frames);
		for (size_t frame = 0; frame < frames; ++frame)
		{
			float sum = 0.f;
			for (uint16_t channel = 0; channel < channels; ++channel)
			{
				sum += ReadSample(data + frame * frameBytes + channel * (bits / 8), bits, isFloat);
			}
			mono[frame] = sum / (float)channels;
		}

		// Resample to kSampleRate (linear interpolation: fine for effects, which are mostly noise and thumps).
		if (rate != kSampleRate && frames > 1)
		{
			const double step = (double)rate / (double)kSampleRate;
			const size_t outFrames = (size_t)((double)(frames - 1) / step) + 1;
			std::vector<float> resampled(outFrames);
			for (size_t i = 0; i < outFrames; ++i)
			{
				const double position = (double)i * step;
				const size_t index = std::min((size_t)position, frames - 2);
				const float t = (float)(position - (double)index);
				resampled[i] = mono[index] + (mono[index + 1] - mono[index]) * t;
			}
			mono.swap(resampled);
		}

		outSamples = synth::ToPcm16(mono);
		return true;
	}

}
