#pragma once

#include "audio/SoundBank.h"

#include <vector>

namespace ge
{
	/** Every sound ScanPass has; the value is its SoundId (its place in MakeFootballSounds). */
	enum class Sound : SoundId
	{
		Kick,
		Touch,
		Bounce,
		Whistle,
		UiClick,
		RollLoop,		// the ball rolling over the grass; volume and pitch follow its speed
		ZoneHumLoop,	// the ENDLESS dead zone; louder and higher as it closes in
		WindLoop,		// ambience; follows the grass's wind strength
		Scuff,			// studs dug into the grass: a tackle's wind-up
		Tackle,			// a tackle landing: a boot through the ball and a body
		Footstep,		// a footfall on grass: an opponent creeping up behind you
		Count
	};

	inline SoundId ToId(Sound sound) { return (SoundId)sound; }

	/**
	 * The game's sound list for SoundBank: file names (assets/sounds/<name>.wav), buses, loops, spam
	 * rules, and the built-in placeholder recipes made with audio/Synth.
	 */
	std::vector<SoundDesc> MakeFootballSounds();
}
