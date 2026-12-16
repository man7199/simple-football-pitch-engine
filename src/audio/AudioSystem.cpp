#include "audio/AudioSystem.h"

#include "core/JobSystem.h"
#include "core/Log.h"

#include <Windows.h>
#include <xaudio2.h>
#include <x3daudio.h>

#include <algorithm>
#include <cmath>

// XAudio2 2.9 ships with Windows 10 and later; X3DAudio lives in the same library.
#pragma comment(lib, "xaudio2.lib")

using namespace DirectX;

namespace ge
{
	namespace
	{
		constexpr float kMaxPitch = 4.f;	// MaxFrequencyRatio of every source voice

		WAVEFORMATEX GetClipFormat()
		{
			WAVEFORMATEX format = {};
			format.wFormatTag = WAVE_FORMAT_PCM;
			format.nChannels = 1;
			format.nSamplesPerSec = SoundBank::kSampleRate;
			format.wBitsPerSample = 16;
			format.nBlockAlign = 2;
			format.nAvgBytesPerSec = SoundBank::kSampleRate * 2;
			return format;
		}

		X3DAUDIO_VECTOR ToX3D(const XMFLOAT3& v)
		{
			X3DAUDIO_VECTOR out;
			out.x = v.x;
			out.y = v.y;
			out.z = v.z;
			return out;
		}

		XMFLOAT3 Normalized(const XMFLOAT3& v, const XMFLOAT3& fallback)
		{
			const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
			return length > 1e-5f ? XMFLOAT3{ v.x / length, v.y / length, v.z / length } : fallback;
		}

		/** Moves current towards target by at most rate * deltaSeconds. */
		float Approach(float current, float target, float rate, float deltaSeconds)
		{
			const float step = rate * deltaSeconds;
			return current < target ? std::min(current + step, target) : std::max(current - step, target);
		}
	}

	bool AudioSystem::Initialize(const std::string& soundFolder, std::vector<SoundDesc> sounds, JobSystem* jobs)
	{
		// XAudio2 is a COM-style API. Initialising COM twice is fine; a different mode set by someone
		// else (RPC_E_CHANGED_MODE) also works for XAudio2, so only that call is not undone at the end.
		const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		m_ComInitialized = SUCCEEDED(com);

		if (FAILED(XAudio2Create(&m_XAudio, 0, XAUDIO2_DEFAULT_PROCESSOR)))
		{
			GE_LOG("Audio: XAudio2 could not start; no sound");
			Shutdown();
			return false;
		}
		if (FAILED(m_XAudio->CreateMasteringVoice(&m_Master)))
		{
			GE_LOG("Audio: no output device; no sound");
			Shutdown();
			return false;
		}

		XAUDIO2_VOICE_DETAILS masterDetails = {};
		m_Master->GetVoiceDetails(&masterDetails);
		m_OutputChannels = std::clamp(masterDetails.InputChannels, 1u, 8u);
		DWORD channelMask = 0;
		m_Master->GetChannelMask(&channelMask);
		if (channelMask == 0)
		{
			channelMask = m_OutputChannels == 1 ? SPEAKER_MONO : SPEAKER_STEREO;	// some devices report none
		}
		// X3DAudio works in our world units: the speed of sound only matters for Doppler, which is off.
		if (FAILED(X3DAudioInitialize(channelMask, X3DAUDIO_SPEED_OF_SOUND * 100.f, m_X3DInstance)))
		{
			GE_LOG("Audio: X3DAudio could not start; no sound");
			Shutdown();
			return false;
		}

		// One submix voice per bus, with as many channels as the speakers: every bus has its own volume.
		for (size_t bus = 0; bus < (size_t)SoundBus::Count; ++bus)
		{
			if (FAILED(m_XAudio->CreateSubmixVoice(&m_Buses[bus], m_OutputChannels, masterDetails.InputSampleRate)))
			{
				GE_LOG("Audio: could not create the mix buses; no sound");
				Shutdown();
				return false;
			}
		}

		m_Bank.Load(soundFolder, std::move(sounds), jobs);
		m_Loops.assign(m_Bank.GetCount(), LoopVoice());
		m_LastPlayTime.assign(m_Bank.GetCount(), -1.0e9);

		// The voice pool, all in the one clip format, sending to the Effects bus until told otherwise.
		const WAVEFORMATEX format = GetClipFormat();
		for (int i = 0; i < kVoiceCount; ++i)
		{
			XAUDIO2_SEND_DESCRIPTOR send = { 0, m_Buses[(size_t)SoundBus::Effects] };
			const XAUDIO2_VOICE_SENDS sends = { 1, &send };
			if (FAILED(m_XAudio->CreateSourceVoice(&m_OneShots[i].Voice, &format, 0, kMaxPitch, nullptr, &sends)))
			{
				m_OneShots[i].Voice = nullptr;
			}
			m_VoiceBus[i] = SoundBus::Effects;
		}

		// A voice per loop, its clip queued once and looping forever; it is started and stopped as needed.
		for (size_t i = 0; i < m_Bank.GetCount(); ++i)
		{
			const SoundId sound = (SoundId)i;
			const SoundClip& clip = m_Bank.Get(sound);
			if (!m_Bank.GetDesc(sound).Loop || clip.Samples.empty())
			{
				continue;
			}
			XAUDIO2_SEND_DESCRIPTOR send = { 0, m_Buses[(size_t)m_Bank.GetDesc(sound).Bus] };
			const XAUDIO2_VOICE_SENDS sends = { 1, &send };
			LoopVoice& loop = m_Loops[i];
			if (FAILED(m_XAudio->CreateSourceVoice(&loop.Voice, &format, 0, kMaxPitch, nullptr, &sends)))
			{
				loop.Voice = nullptr;
				continue;
			}
			XAUDIO2_BUFFER buffer = {};
			buffer.AudioBytes = (UINT32)(clip.Samples.size() * sizeof(int16_t));
			buffer.pAudioData = reinterpret_cast<const BYTE*>(clip.Samples.data());
			buffer.LoopCount = XAUDIO2_LOOP_INFINITE;
			loop.Voice->SubmitSourceBuffer(&buffer);
			loop.Voice->SetVolume(0.f);
		}

		m_Ready = true;
		GE_LOG("Audio: XAudio2, %u output channels, %d voices", m_OutputChannels, kVoiceCount);
		return true;
	}

	void AudioSystem::Shutdown()
	{
		// Source voices first (they send to the buses), then the buses, then the master, then the engine.
		for (OneShot& slot : m_OneShots)
		{
			if (slot.Voice != nullptr)
			{
				slot.Voice->DestroyVoice();
				slot.Voice = nullptr;
			}
		}
		for (LoopVoice& loop : m_Loops)
		{
			if (loop.Voice != nullptr)
			{
				loop.Voice->DestroyVoice();
				loop.Voice = nullptr;
			}
		}
		for (IXAudio2SubmixVoice*& bus : m_Buses)
		{
			if (bus != nullptr)
			{
				bus->DestroyVoice();
				bus = nullptr;
			}
		}
		if (m_Master != nullptr)
		{
			m_Master->DestroyVoice();
			m_Master = nullptr;
		}
		if (m_XAudio != nullptr)
		{
			m_XAudio->Release();
			m_XAudio = nullptr;
		}
		if (m_ComInitialized)
		{
			CoUninitialize();
			m_ComInitialized = false;
		}
		m_Ready = false;
	}

	float AudioSystem::RandomJitter(float amount)
	{
		// xorshift: cheap, and plenty for "not the same twice".
		m_RandomState ^= m_RandomState << 13;
		m_RandomState ^= m_RandomState >> 17;
		m_RandomState ^= m_RandomState << 5;
		const float unit = (float)(m_RandomState & 0xFFFFFF) / (float)0xFFFFFF;	// 0..1
		return (unit * 2.f - 1.f) * amount;
	}

	bool AudioSystem::IsBusy(const OneShot& slot) const
	{
		if (slot.Voice == nullptr)
		{
			return true;	// never usable
		}
		XAUDIO2_VOICE_STATE state = {};
		slot.Voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
		return state.BuffersQueued > 0;
	}

	int AudioSystem::GetBusyVoiceCount() const
	{
		int busy = 0;
		for (const OneShot& slot : m_OneShots)
		{
			busy += (slot.Voice != nullptr && IsBusy(slot)) ? 1 : 0;
		}
		for (const LoopVoice& loop : m_Loops)
		{
			busy += loop.Playing ? 1 : 0;
		}
		return busy;
	}

	void AudioSystem::Route(IXAudio2SourceVoice* voice, SoundBus bus, bool positional, const XMFLOAT3& position)
	{
		// X3DAudio turns "where the sound is, where the ears are" into one level per speaker. A sound
		// without a position is put just in front of the listener, which centres it.
		X3DAUDIO_LISTENER listener = {};
		listener.OrientFront = ToX3D(m_ListenerForward);
		listener.OrientTop = ToX3D(m_ListenerUp);
		listener.Position = ToX3D(m_ListenerPosition);

		X3DAUDIO_EMITTER emitter = {};
		emitter.ChannelCount = 1;
		emitter.CurveDistanceScaler = kFullVolumeDistance;
		emitter.OrientFront = listener.OrientFront;
		emitter.OrientTop = listener.OrientTop;
		const XMFLOAT3 where = positional ? position
			: XMFLOAT3{ m_ListenerPosition.x + m_ListenerForward.x, m_ListenerPosition.y + m_ListenerForward.y, m_ListenerPosition.z + m_ListenerForward.z };
		emitter.Position = ToX3D(where);

		float matrix[8] = {};
		X3DAUDIO_DSP_SETTINGS dsp = {};
		dsp.SrcChannelCount = 1;
		dsp.DstChannelCount = m_OutputChannels;
		dsp.pMatrixCoefficients = matrix;
		X3DAudioCalculate(m_X3DInstance, &listener, &emitter, X3DAUDIO_CALCULATE_MATRIX, &dsp);

		voice->SetOutputMatrix(m_Buses[(size_t)bus], 1, m_OutputChannels, matrix);
	}

	void AudioSystem::Play(SoundId sound, const PlayParams& params)
	{
		if (!m_Ready || !m_Bank.IsValid(sound) || m_Bank.GetDesc(sound).Loop)
		{
			return;
		}
		const SoundClip& clip = m_Bank.Get(sound);
		if (clip.Samples.empty())
		{
			return;
		}

		// Spam rules.
		const SoundDesc& rule = m_Bank.GetDesc(sound);
		if (m_Time - m_LastPlayTime[sound] < rule.MinInterval)
		{
			++m_Skipped;
			return;
		}
		int playing = 0;
		for (const OneShot& slot : m_OneShots)
		{
			playing += (slot.Clip == sound && IsBusy(slot)) ? 1 : 0;
		}
		if (playing >= rule.MaxInstances)
		{
			++m_Skipped;
			return;
		}

		// A free voice, or else the one that has played longest.
		int chosen = -1;
		for (int i = 0; i < kVoiceCount && chosen < 0; ++i)
		{
			if (m_OneShots[i].Voice != nullptr && !IsBusy(m_OneShots[i]))
			{
				chosen = i;
			}
		}
		if (chosen < 0)
		{
			for (int i = 0; i < kVoiceCount; ++i)
			{
				if (m_OneShots[i].Voice != nullptr && (chosen < 0 || m_OneShots[i].StartTime < m_OneShots[chosen].StartTime))
				{
					chosen = i;
				}
			}
		}
		if (chosen < 0)
		{
			return;
		}

		OneShot& slot = m_OneShots[chosen];
		IXAudio2SourceVoice* voice = slot.Voice;
		voice->Stop();
		voice->FlushSourceBuffers();

		// The bus this sound belongs to.
		const SoundBus bus = rule.Bus;
		if (m_VoiceBus[chosen] != bus)
		{
			XAUDIO2_SEND_DESCRIPTOR send = { 0, m_Buses[(size_t)bus] };
			const XAUDIO2_VOICE_SENDS sends = { 1, &send };
			voice->SetOutputVoices(&sends);
			m_VoiceBus[chosen] = bus;
		}
		Route(voice, bus, params.Positional, params.Position);

		XAUDIO2_BUFFER buffer = {};
		buffer.Flags = XAUDIO2_END_OF_STREAM;
		buffer.AudioBytes = (UINT32)(clip.Samples.size() * sizeof(int16_t));
		buffer.pAudioData = reinterpret_cast<const BYTE*>(clip.Samples.data());
		voice->SubmitSourceBuffer(&buffer);

		const float volume = std::max(params.Volume * (1.f + RandomJitter(params.VolumeJitter)), 0.f);
		const float pitch = std::clamp(params.Pitch * (1.f + RandomJitter(params.PitchJitter)), 0.1f, kMaxPitch);
		voice->SetVolume(volume);
		voice->SetFrequencyRatio(pitch);
		voice->Start(0);

		slot.Clip = sound;
		slot.StartTime = m_Time;
		m_LastPlayTime[sound] = m_Time;
	}

	void AudioSystem::SetLoop(SoundId sound, float volume, float pitch, const XMFLOAT3* position)
	{
		if (!m_Ready || !m_Bank.IsValid(sound) || !m_Bank.GetDesc(sound).Loop)
		{
			return;
		}
		LoopVoice& loop = m_Loops[sound];
		loop.Target = std::max(volume, 0.f);
		loop.TargetPitch = std::clamp(pitch, 0.1f, kMaxPitch);
		loop.Positional = position != nullptr;
		if (position != nullptr)
		{
			loop.Position = *position;
		}
	}

	void AudioSystem::SilenceLoops()
	{
		for (LoopVoice& loop : m_Loops)
		{
			loop.Target = 0.f;
		}
	}

	void AudioSystem::SetListener(const XMFLOAT3& position, const XMFLOAT3& forward, const XMFLOAT3& up)
	{
		m_ListenerPosition = position;
		m_ListenerForward = Normalized(forward, { 1.f, 0.f, 0.f });
		// X3DAudio wants the two directions exactly at right angles: take out the part of up along forward.
		const float along = up.x * m_ListenerForward.x + up.y * m_ListenerForward.y + up.z * m_ListenerForward.z;
		const XMFLOAT3 orthogonal = { up.x - m_ListenerForward.x * along, up.y - m_ListenerForward.y * along, up.z - m_ListenerForward.z * along };
		m_ListenerUp = Normalized(orthogonal, { 0.f, 0.f, 1.f });
	}

	void AudioSystem::Update(float deltaSeconds)
	{
		if (!m_Ready)
		{
			return;
		}
		m_Time += std::max(deltaSeconds, 0.f);

		// Buses: the user's volume times the game's ducking, eased so a menu opening does not cut.
		m_Master->SetVolume(Muted ? 0.f : std::clamp(MasterVolume, 0.f, 1.f));
		for (size_t bus = 0; bus < (size_t)SoundBus::Count; ++bus)
		{
			const float target = std::clamp(BusVolume[bus], 0.f, 1.f) * std::clamp(m_BusDuck[bus], 0.f, 1.f);
			m_BusApplied[bus] = Approach(m_BusApplied[bus], target, 3.f, deltaSeconds);
			m_Buses[bus]->SetVolume(m_BusApplied[bus]);
		}

		// Loops: ease towards the target, start when they become audible, stop once silent.
		for (size_t i = 0; i < m_Loops.size(); ++i)
		{
			LoopVoice& loop = m_Loops[i];
			if (loop.Voice == nullptr)
			{
				continue;
			}
			loop.Volume = Approach(loop.Volume, loop.Target, 4.f, deltaSeconds);
			loop.Pitch = Approach(loop.Pitch, loop.TargetPitch, 2.f, deltaSeconds);

			if (loop.Volume > 0.f && !loop.Playing)
			{
				loop.Voice->Start(0);
				loop.Playing = true;
			}
			if (loop.Playing)
			{
				loop.Voice->SetVolume(loop.Volume);
				loop.Voice->SetFrequencyRatio(loop.Pitch);
				Route(loop.Voice, m_Bank.GetDesc((SoundId)i).Bus, loop.Positional, loop.Position);
			}
			if (loop.Volume <= 0.f && loop.Target <= 0.f && loop.Playing)
			{
				loop.Voice->Stop();
				loop.Playing = false;
			}
		}
	}
}
