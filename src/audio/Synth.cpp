#include "audio/Synth.h"

#include <algorithm>
#include <cmath>

namespace ge::synth
{
	void Normalize(std::vector<float>& samples, float peak)
	{
		float loudest = 0.f;
		for (float s : samples)
		{
			loudest = std::max(loudest, std::fabs(s));
		}
		if (loudest > 0.f)
		{
			for (float& s : samples)
			{
				s *= peak / loudest;
			}
		}
	}

	std::vector<float> CrossfadeLoop(const std::vector<float>& longer, size_t length)
	{
		const size_t fade = longer.size() - length;
		std::vector<float> loop(longer.begin(), longer.begin() + (std::ptrdiff_t)length);
		for (size_t i = 0; i < fade; ++i)
		{
			const float t = (float)i / (float)fade;
			loop[i] = longer[i] * t + longer[length + i] * (1.f - t);
		}
		return loop;
	}

	LowPass::LowPass(float cutoffHz)
		: Coefficient(1.f - std::exp(-2.f * kPi * cutoffHz / kRate))
	{
	}

	std::vector<float> Thump(float seconds, float baseHz, float sweepHz, float sweepTime, float decay, float slap, float slapDecay, float swish, std::mt19937& random)
	{
		std::uniform_real_distribution<float> noise(-1.f, 1.f);
		const size_t count = (size_t)(seconds * kRate);
		std::vector<float> out(count);
		LowPass swishFilter(900.f);
		float previousNoise = 0.f;
		float phase = 0.f;
		for (size_t i = 0; i < count; ++i)
		{
			const float t = (float)i / kRate;
			const float frequency = baseHz + sweepHz * std::exp(-t / sweepTime);
			phase += 2.f * kPi * frequency / kRate;
			const float body = std::sin(phase) * std::exp(-t / decay);

			// The slap: noise with its low end removed (the difference of two samples), gone in milliseconds.
			const float white = noise(random);
			const float slapNoise = (white - previousNoise) * 0.5f * std::exp(-t / slapDecay);
			previousNoise = white;

			// Grass brushing: low-passed noise that fades a little slower.
			const float grass = swishFilter(white) * std::exp(-t / (decay * 1.5f));

			// A short fade-in so the start does not click.
			const float attack = std::min(t / 0.0015f, 1.f);
			out[i] = attack * (std::tanh(body * 1.6f) + slap * slapNoise + swish * grass * 3.f);
		}
		return out;
	}

	std::vector<int16_t> ToPcm16(const std::vector<float>& samples)
	{
		std::vector<int16_t> out(samples.size());
		for (size_t i = 0; i < samples.size(); ++i)
		{
			out[i] = (int16_t)std::lround(std::clamp(samples[i], -1.f, 1.f) * 32767.f);
		}
		return out;
	}
}
