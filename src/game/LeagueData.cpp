#include "game/LeagueData.h"

#include <algorithm>
#include <cmath>

namespace ge::football::league
{
	namespace
	{
		/** Standard deviations from the mean below which this share of a normal distribution lies. */
		float GetDeviations(float share)
		{
			// Abramowitz and Stegun 26.2.23 (off by less than 0.0005).
			const float p = std::clamp(share, 0.01f, 0.99f);
			const float t = std::sqrt(-2.f * std::log(std::min(p, 1.f - p)));
			const float z = t - (2.515517f + 0.802853f * t + 0.010328f * t * t) / (1.f + 1.432788f * t + 0.189269f * t * t + 0.001308f * t * t * t);
			return p < 0.5f ? -z : z;
		}
	}

	float GetTopSpeed(Line line, float rank, float spread)
	{
		const Measured& speed = kTopSpeed[std::clamp((int)line, 0, kLineCount - 1)];
		return std::clamp(speed.Mean + speed.Deviation * GetDeviations(rank) * spread, 500.f, kRecordSpeed);
	}

	float GetReactionTime(float rank, float spread)
	{
		// Quicker is less, and nobody reacts in no time however much they are made to differ.
		return std::max(kReactionTime.Mean - kReactionTime.Deviation * GetDeviations(rank) * spread, 0.1f);
	}
}
