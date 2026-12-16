#pragma once

#include "audio/SoundBank.h"

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <vector>

struct IXAudio2;
struct IXAudio2MasteringVoice;
struct IXAudio2SubmixVoice;
struct IXAudio2SourceVoice;
struct IXAudio2Voice;

namespace ge
{
	class JobSystem;

	/**
	 * Sound output with XAudio2 (Windows' game audio API) and X3DAudio (its 3D panning helper).
	 *
	 *   source voices --> bus submix voices (Effects, Ambience, UI) --> mastering voice --> speakers
	 *
	 * One-shots (kick, bounce, ...) share a pool of kVoiceCount source voices. Every clip has the same
	 * format (SoundBank converts them), so any free voice can play any sound; nothing is created while
	 * the game runs. A voice is free when its queue is empty (polled with GetState, so there are no
	 * callbacks from the audio thread to synchronise with). When all are busy, the oldest is taken.
	 *
	 * Spam control, per sound (SoundDesc): a minimum gap between two plays, and a maximum number playing
	 * at once (a settling ball fires a bounce every few frames).
	 *
	 * The engine does not know which sounds a game has: the game hands its list (SoundDesc) to
	 * Initialize and plays them by SoundId.
	 *
	 * Loops (rolling, the dead zone, wind) each have their own voice. The game sets a target volume,
	 * pitch and position every frame, and Update moves towards them smoothly, so nothing clicks.
	 *
	 * 3D: a positional sound is panned and attenuated from the listener (the camera) by X3DAudio;
	 * full volume up to kFullVolumeDistance, then falling off with distance. World units are cm.
	 *
	 * Without an audio device every call does nothing; the game runs silent.
	 */
	class AudioSystem
	{
	public:
		static constexpr int kVoiceCount = 32;
		static constexpr float kFullVolumeDistance = 500.f;	// cm

		struct PlayParams
		{
			float Volume = 1.f;
			float Pitch = 1.f;					// playback speed: 2 = an octave up
			float VolumeJitter = 0.f;			// +- random part, so repeats do not sound identical
			float PitchJitter = 0.f;
			bool Positional = false;
			DirectX::XMFLOAT3 Position = { 0.f, 0.f, 0.f };
		};

		/**
		 * Starts XAudio2 and loads (or makes) the game's sounds from soundFolder; jobs (may be null) makes
		 * the placeholders in parallel. False: no sound, the game goes on.
		 */
		bool Initialize(const std::string& soundFolder, std::vector<SoundDesc> sounds, JobSystem* jobs);
		void Shutdown();
		bool IsReady() const { return m_Ready; }

		/** Plays a one-shot sound (not a loop). It may be skipped by the spam rules. */
		void Play(SoundId sound, const PlayParams& params);

		/** What a loop should do now: volume 0 lets it fade out and stop. position null = not positional. */
		void SetLoop(SoundId sound, float volume, float pitch, const DirectX::XMFLOAT3* position);
		/** Fades every loop out (leaving play mode). */
		void SilenceLoops();

		/** The ears: the camera. forward and up need not be exactly orthogonal. */
		void SetListener(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& forward, const DirectX::XMFLOAT3& up);

		/** The game's own lowering of a bus (menus turn the game down); multiplied with the user's volume. */
		void SetBusDuck(SoundBus bus, float factor) { m_BusDuck[(size_t)bus] = factor; }

		/** Smooths loop and bus volumes and re-pans positional loops. Once a frame. */
		void Update(float deltaSeconds);

		// ---- User settings (Audio panel, saved) ----
		float MasterVolume = 0.8f;
		float BusVolume[(size_t)SoundBus::Count] = { 1.f, 0.6f, 0.7f };
		bool Muted = false;

		// ---- For the Audio panel ----
		int GetBusyVoiceCount() const;
		uint32_t GetOutputChannels() const { return m_OutputChannels; }
		const SoundBank& GetBank() const { return m_Bank; }
		int GetSkippedCount() const { return m_Skipped; }

	private:
		struct OneShot
		{
			IXAudio2SourceVoice* Voice = nullptr;
			SoundId Clip = kNoSound;
			double StartTime = -1.0;
		};

		struct LoopVoice
		{
			IXAudio2SourceVoice* Voice = nullptr;
			float Volume = 0.f;		// now (smoothed)
			float Target = 0.f;		// asked for
			float Pitch = 1.f;
			float TargetPitch = 1.f;
			bool Positional = false;
			DirectX::XMFLOAT3 Position = { 0.f, 0.f, 0.f };
			bool Playing = false;
		};

		bool IsBusy(const OneShot& slot) const;
		/** Points a source voice at its bus and pans it (centred if not positional). */
		void Route(IXAudio2SourceVoice* voice, SoundBus bus, bool positional, const DirectX::XMFLOAT3& position);
		float RandomJitter(float amount);

		IXAudio2* m_XAudio = nullptr;
		IXAudio2MasteringVoice* m_Master = nullptr;
		IXAudio2SubmixVoice* m_Buses[(size_t)SoundBus::Count] = {};
		OneShot m_OneShots[kVoiceCount];
		std::vector<LoopVoice> m_Loops;			// one per sound; used only for the loop sounds
		SoundBus m_VoiceBus[kVoiceCount] = {};		// where each one-shot voice is routed now

		uint8_t m_X3DInstance[20] = {};				// X3DAUDIO_HANDLE
		uint32_t m_OutputChannels = 2;
		DirectX::XMFLOAT3 m_ListenerPosition = { 0.f, 0.f, 0.f };
		DirectX::XMFLOAT3 m_ListenerForward = { 1.f, 0.f, 0.f };
		DirectX::XMFLOAT3 m_ListenerUp = { 0.f, 0.f, 1.f };

		float m_BusDuck[(size_t)SoundBus::Count] = { 1.f, 1.f, 1.f };
		float m_BusApplied[(size_t)SoundBus::Count] = { 1.f, 1.f, 1.f };
		std::vector<double> m_LastPlayTime;	// per sound
		double m_Time = 0.0;
		uint32_t m_RandomState = 0x9E3779B9u;
		int m_Skipped = 0;

		SoundBank m_Bank;
		bool m_Ready = false;
		bool m_ComInitialized = false;
	};
}
