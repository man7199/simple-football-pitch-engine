#include "game/FootballSounds.h"

#include "audio/Synth.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace ge
{
	using namespace synth;

	std::vector<SoundDesc> MakeFootballSounds()
	{
		// In the order of the Sound enum: a Sound is the index into this list.
		std::vector<SoundDesc> sounds;
		// Kick
		{
			SoundDesc desc;
			desc.FileName = "kick";
			desc.Bus = SoundBus::Effects;
			desc.Loop = false;
			desc.MinInterval = 0.03f;
			desc.MaxInstances = 4;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 0u);	// fixed seed: the same sound every run
				std::vector<float> out;
				// Deep and punchy: the pitch drops from about 200 Hz to 55 Hz in a few hundredths of a second.
				out = Thump(0.30f, 55.f, 150.f, 0.025f, 0.075f, 0.9f, 0.006f, 0.15f, random);
				Normalize(out, 0.9f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// Touch
		{
			SoundDesc desc;
			desc.FileName = "touch";
			desc.Bus = SoundBus::Effects;
			desc.Loop = false;
			desc.MinInterval = 0.08f;
			desc.MaxInstances = 2;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 1u);	// fixed seed: the same sound every run
				std::vector<float> out;
				// A short, higher, softer cushioning touch.
				out = Thump(0.16f, 90.f, 110.f, 0.018f, 0.04f, 0.35f, 0.004f, 0.25f, random);
				Normalize(out, 0.6f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// Bounce
		{
			SoundDesc desc;
			desc.FileName = "bounce";
			desc.Bus = SoundBus::Effects;
			desc.Loop = false;
			desc.MinInterval = 0.06f;
			desc.MaxInstances = 3;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 2u);	// fixed seed: the same sound every run
				std::vector<float> out;
				// Like the kick without the boot: mostly the ball and the grass.
				out = Thump(0.22f, 65.f, 70.f, 0.02f, 0.055f, 0.15f, 0.003f, 0.45f, random);
				Normalize(out, 0.75f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// Whistle
		{
			SoundDesc desc;
			desc.FileName = "whistle";
			desc.Bus = SoundBus::Effects;
			desc.Loop = false;
			desc.MinInterval = 0.3f;
			desc.MaxInstances = 1;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 3u);	// fixed seed: the same sound every run
				std::uniform_real_distribution<float> noise(-1.f, 1.f);
				std::vector<float> out;
				// A pea whistle: a high tone warbled by the pea (about 30 Hz), with some breath in it.
				const size_t count = (size_t)(0.75f * kRate);
				out.resize(count);
				LowPass breath(5000.f);
				float phase = 0.f;
				for (size_t i = 0; i < count; ++i)
				{
					const float t = (float)i / kRate;
					const float trill = std::sin(2.f * kPi * 31.f * t);
					phase += 2.f * kPi * (2850.f + 110.f * trill) / kRate;
					const float envelope = std::min(t / 0.02f, 1.f) * std::min((0.75f - t) / 0.08f, 1.f);
					out[i] = envelope * ((0.78f + 0.22f * trill) * std::sin(phase) + 0.12f * breath(noise(random)));
				}
				Normalize(out, 0.7f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// UiClick
		{
			SoundDesc desc;
			desc.FileName = "ui_click";
			desc.Bus = SoundBus::Ui;
			desc.Loop = false;
			desc.MinInterval = 0.03f;
			desc.MaxInstances = 2;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 4u);	// fixed seed: the same sound every run
				std::uniform_real_distribution<float> noise(-1.f, 1.f);
				std::vector<float> out;
				const size_t count = (size_t)(0.05f * kRate);
				out.resize(count);
				for (size_t i = 0; i < count; ++i)
				{
					const float t = (float)i / kRate;
					out[i] = std::exp(-t / 0.01f) * (std::sin(2.f * kPi * 1800.f * t) + 0.15f * noise(random));
				}
				Normalize(out, 0.5f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// RollLoop
		{
			SoundDesc desc;
			desc.FileName = "roll_loop";
			desc.Bus = SoundBus::Effects;
			desc.Loop = true;
			desc.MinInterval = 0.f;
			desc.MaxInstances = 1;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 5u);	// fixed seed: the same sound every run
				std::uniform_real_distribution<float> noise(-1.f, 1.f);
				std::vector<float> out;
				// Grass brushing under a rolling ball: low-passed noise with a slow random swell. Its pitch
				// (playback speed) follows the ball, so one second of it is enough.
				const size_t length = (size_t)(1.0f * kRate);
				const size_t fade = (size_t)(0.15f * kRate);
				std::vector<float> longer(length + fade);
				LowPass body(450.f);
				LowPass hiss(2500.f);
				LowPass swell(3.f);
				for (float& s : longer)
				{
					const float white = noise(random);
					const float level = 0.6f + 2.5f * std::fabs(swell(noise(random)));
					s = level * (body(white) * 2.f + 0.25f * (white - hiss(white)) * 0.3f);
				}
				out = CrossfadeLoop(longer, length);
				Normalize(out, 0.7f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// ZoneHumLoop
		{
			SoundDesc desc;
			desc.FileName = "zone_hum_loop";
			desc.Bus = SoundBus::Effects;
			desc.Loop = true;
			desc.MinInterval = 0.f;
			desc.MaxInstances = 1;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 6u);	// fixed seed: the same sound every run
				std::uniform_real_distribution<float> noise(-1.f, 1.f);
				std::vector<float> out;
				// A deep, uneasy hum: two tones half a hertz apart (they beat once every two seconds),
				// overtones, a slow tremolo and some crackle. Every period fits the 2 s loop a whole number
				// of times, so the tones loop without a seam by themselves; only the crackle (noise) needs
				// its end cross-faded into its start.
				const size_t count = (size_t)(2.0f * kRate);
				const size_t fade = (size_t)(0.05f * kRate);
				std::vector<float> crackleLonger(count + fade);
				LowPass crackleFilter(1200.f);
				for (float& c : crackleLonger)
				{
					c = crackleFilter(noise(random));
				}
				const std::vector<float> crackle = CrossfadeLoop(crackleLonger, count);

				out.resize(count);
				for (size_t i = 0; i < count; ++i)
				{
					const float t = (float)i / kRate;
					const float tone = std::sin(2.f * kPi * 55.f * t) + std::sin(2.f * kPi * 55.5f * t)
					+ 0.5f * std::sin(2.f * kPi * 110.f * t) + 0.25f * std::sin(2.f * kPi * 165.f * t);
					const float tremolo = 0.75f + 0.25f * std::sin(2.f * kPi * 3.f * t);
					out[i] = std::tanh(0.6f * tone) * tremolo + 0.15f * crackle[i];
				}
				Normalize(out, 0.8f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// WindLoop
		{
			SoundDesc desc;
			desc.FileName = "wind_loop";
			desc.Bus = SoundBus::Ambience;
			desc.Loop = true;
			desc.MinInterval = 0.f;
			desc.MaxInstances = 1;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 7u);	// fixed seed: the same sound every run
				std::uniform_real_distribution<float> noise(-1.f, 1.f);
				std::vector<float> out;
				// Wind over an open pitch: dark noise with slow gusts.
				const size_t length = (size_t)(6.0f * kRate);
				const size_t fade = (size_t)(0.5f * kRate);
				std::vector<float> longer(length + fade);
				LowPass first(500.f);
				LowPass second(350.f);
				LowPass gust(0.4f);
				for (float& s : longer)
				{
					const float level = 0.5f + 6.f * std::fabs(gust(noise(random)));
					s = level * second(first(noise(random)));
				}
				out = CrossfadeLoop(longer, length);
				Normalize(out, 0.6f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// Scuff
		{
			SoundDesc desc;
			desc.FileName = "scuff";
			desc.Bus = SoundBus::Effects;
			desc.Loop = false;
			desc.MinInterval = 0.1f;
			desc.MaxInstances = 3;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 8u);	// fixed seed: the same sound every run
				std::uniform_real_distribution<float> noise(-1.f, 1.f);
				std::vector<float> out;
				// Studs dug into turf: two quick, gritty scrapes (band-passed noise with a fast attack),
				// the second a little lower, and a soft thud of weight under them.
				const size_t count = (size_t)(0.28f * kRate);
				out.resize(count);
				LowPass high(3200.f);
				LowPass low(700.f);
				const std::vector<float> thud = Thump(0.28f, 70.f, 40.f, 0.02f, 0.05f, 0.f, 0.003f, 0.f, random);
				for (size_t i = 0; i < count; ++i)
				{
					const float t = (float)i / kRate;
					const float first = t < 0.11f ? std::sin(kPi * t / 0.11f) : 0.f;
					const float second = t > 0.09f && t < 0.24f ? std::sin(kPi * (t - 0.09f) / 0.15f) : 0.f;
					const float white = noise(random);
					const float band = high(white) - low(white);
					out[i] = band * (first + 0.7f * second) * 1.6f + 0.35f * thud[std::min(i, thud.size() - 1)];
				}
				Normalize(out, 0.7f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// Tackle
		{
			SoundDesc desc;
			desc.FileName = "tackle";
			desc.Bus = SoundBus::Effects;
			desc.Loop = false;
			desc.MinInterval = 0.1f;
			desc.MaxInstances = 2;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 9u);	// fixed seed: the same sound every run
				std::vector<float> out;
				// A hard, low hit (boot and ball together) and a longer, duller one (bodies).
				const std::vector<float> boot = Thump(0.35f, 60.f, 160.f, 0.02f, 0.06f, 0.8f, 0.005f, 0.2f, random);
				const std::vector<float> body = Thump(0.35f, 45.f, 40.f, 0.03f, 0.12f, 0.2f, 0.01f, 0.35f, random);
				out.resize(boot.size());
				const size_t delay = (size_t)(0.03f * kRate);
				for (size_t i = 0; i < out.size(); ++i)
				{
					out[i] = boot[i] + (i >= delay && i - delay < body.size() ? 0.8f * body[i - delay] : 0.f);
				}
				Normalize(out, 0.95f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}

		// Footstep
		{
			SoundDesc desc;
			desc.FileName = "footstep";
			desc.Bus = SoundBus::Effects;
			desc.Loop = false;
			desc.MinInterval = 0.08f;
			desc.MaxInstances = 3;
			desc.Generate = []()
			{
				std::mt19937 random(1234u + 10u);	// fixed seed: the same sound every run
				std::uniform_real_distribution<float> noise(-1.f, 1.f);
				std::vector<float> out;
				// A stud landing in turf: a soft, low heel thud and a short brush of grass (noise between
				// about 600 Hz and 2.5 kHz), quieter than the scuff of a tackle's crouch.
				const size_t count = (size_t)(0.16f * kRate);
				out.resize(count);
				LowPass high(2500.f);
				LowPass low(600.f);
				const std::vector<float> heel = Thump(0.16f, 80.f, 50.f, 0.012f, 0.035f, 0.f, 0.002f, 0.f, random);
				for (size_t i = 0; i < count; ++i)
				{
					const float t = (float)i / kRate;
					const float white = noise(random);
					const float brush = (high(white) - low(white)) * std::exp(-t / 0.03f) * std::min(t / 0.004f, 1.f);
					out[i] = 0.8f * heel[std::min(i, heel.size() - 1)] + 0.9f * brush;
				}
				Normalize(out, 0.6f);
				return out;
			};
			sounds.push_back(std::move(desc));
		}
		return sounds;
	}
}

