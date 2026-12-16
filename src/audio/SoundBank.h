#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ge
{
	class JobSystem;

	/** A sound, by its place in the list the game gave SoundBank::Load. */
	using SoundId = uint16_t;
	constexpr SoundId kNoSound = 0xFFFF;

	/** Which group (and volume slider) a sound belongs to. */
	enum class SoundBus : uint8_t
	{
		Effects,
		Ambience,
		Ui,
		Count
	};

	/** One sound the game wants: where its file is, how it plays, and how to make it if there is no file. */
	struct SoundDesc
	{
		std::string FileName;			// "kick" -> <folder>kick.wav
		SoundBus Bus = SoundBus::Effects;
		bool Loop = false;
		// Spam control for one-shots: the shortest gap between two plays, and how many may play at once.
		float MinInterval = 0.f;
		int MaxInstances = 4;
		/** The placeholder, -1..1 at synth::kRate (audio/Synth.h has the building blocks). */
		std::function<std::vector<float>()> Generate;
	};

	/** One sound, as played: mono, 16-bit, kSampleRate. Whatever a file had is converted when it is loaded. */
	struct SoundClip
	{
		std::vector<int16_t> Samples;
		bool FromFile = false;	// false: made by the desc's Generate (a placeholder)
	};

	/**
	 * Loads the game's sounds from <folder><name>.wav, and makes a placeholder in code for any file that
	 * is not there, so the game always has sound. Real recordings can replace the placeholders one by
	 * one by dropping in a WAV with the same name.
	 *
	 * The list of sounds is the game's (GameModule): the engine only knows how to load, convert and play
	 * them. Placeholders are made in parallel on the job system (each is independent: a pure function
	 * of its recipe), which shortens start-up.
	 *
	 * Every clip is converted to one format (mono, 16-bit, 44.1 kHz) when it is loaded: then every voice
	 * can play every sound, so voices can be kept in a pool instead of being made per play, and mono is
	 * what positional (3D) sound needs anyway.
	 */
	class SoundBank
	{
	public:
		static constexpr uint32_t kSampleRate = 44100;

		/** Fills every clip; folder ends with a slash. jobs may be null (then one after another). */
		void Load(const std::string& folder, std::vector<SoundDesc> sounds, JobSystem* jobs);

		size_t GetCount() const { return m_Descs.size(); }
		bool IsValid(SoundId id) const { return id < m_Descs.size(); }
		const SoundDesc& GetDesc(SoundId id) const { return m_Descs[id]; }
		const SoundClip& Get(SoundId id) const { return m_Clips[id]; }

		/**
		 * Reads a RIFF WAVE file: PCM 8/16/24/32-bit or 32-bit float, any channel count (mixed down to mono)
		 * and rate (resampled linearly to kSampleRate). False with a reason if it cannot.
		 */
		static bool LoadWav(const std::string& path, std::vector<int16_t>& outSamples, std::string& error);

	private:
		std::vector<SoundDesc> m_Descs;
		std::vector<SoundClip> m_Clips;
	};
}
