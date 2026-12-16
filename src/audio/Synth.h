#pragma once

#include <cstdint>
#include <random>
#include <vector>

namespace ge::synth
{
	/**
	 * Small building blocks for making placeholder sounds in code (games use the same tricks for
	 * procedural audio). Samples are floats in -1..1 at kRate; SoundBank converts them to 16-bit.
	 */
	constexpr float kRate = 44100.f;
	constexpr float kPi = 3.14159265f;

	/** Scales so the loudest sample is at peak. */
	void Normalize(std::vector<float>& samples, float peak);

	/**
	 * Makes a loop of length samples seamless: generate length + fade samples, and the extra tail is
	 * faded into the start. Playing it round and round then never jumps.
	 */
	std::vector<float> CrossfadeLoop(const std::vector<float>& longer, size_t length);

	/** A one-pole low-pass: each output moves a fraction of the way to the input. */
	struct LowPass
	{
		float Coefficient;
		float State = 0.f;
		explicit LowPass(float cutoffHz);
		float operator()(float input) { State += (input - State) * Coefficient; return State; }
	};

	/**
	 * Something being struck: a low "thump" whose pitch falls fast (a ball's skin ringing down) plus a
	 * very short burst of noise (a boot's slap) and some brushing. The same recipe with different
	 * numbers is a kick, a soft touch or a bounce.
	 */
	std::vector<float> Thump(float seconds, float baseHz, float sweepHz, float sweepTime, float decay, float slap, float slapDecay, float swish, std::mt19937& random);

	/** -1..1 floats to 16-bit samples (clipped). */
	std::vector<int16_t> ToPcm16(const std::vector<float>& samples);
}
