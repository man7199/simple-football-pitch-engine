#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <vector>

namespace ge
{
	/** What happened, for the sound. Game code only says what happened; ScanPassGame decides how it sounds. */
	enum class SoundEvent : uint8_t
	{
		Kick,		// a pass or a shot (player or bot)
		Touch,		// a soft touch: the ball taken under control, or knocked on by walking into it
		Bounce,		// the ball landing on the grass
		Whistle,	// a run starts (strength 0) or ends (strength 1)
		UiClick,	// a menu button
		Scuff,		// an opponent crouches for a tackle (or a fake one): studs on grass, the tell you can hear
		Tackle,		// a tackle (or a sneak's poke) wins the ball
		Footstep	// an opponent sneaking up: one footfall (strength: how loud)
	};

	struct SoundEventData
	{
		SoundEvent Type = SoundEvent::Kick;
		DirectX::XMFLOAT3 Position = { 0.f, 0.f, 0.f };	// world cm (ignored by non-positional sounds)
		float Strength = 1.f;								// 0..1: a tap .. a full-power shot, a gentle .. hard landing
	};

	/**
	 * A frame's sound events. Components post to it (they know when a ball lands or a kick happens, and
	 * how hard); the game module plays them once a frame (ScanPassGame::UpdateAudio) and clears the list.
	 *
	 * Game code never touches the audio API: it stays testable without a sound card (the native tests
	 * just count events), and how an event sounds (volume from strength, pitch variation, how many at
	 * once) is decided in one place.
	 */
	namespace SoundEvents
	{
		void Post(SoundEvent type, const DirectX::XMFLOAT3& position, float strength);
		const std::vector<SoundEventData>& Get();
		void Clear();
	}
}
