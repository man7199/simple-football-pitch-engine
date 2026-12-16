#include "game/SoundEvents.h"

#include <algorithm>

namespace ge::SoundEvents
{
	namespace
	{
		std::vector<SoundEventData> g_Events;
		constexpr size_t kMaxEvents = 256;	// if nobody plays them (a test, no audio device), they stop piling up
	}

	void Post(SoundEvent type, const DirectX::XMFLOAT3& position, float strength)
	{
		if (g_Events.size() >= kMaxEvents)
		{
			return;
		}
		SoundEventData event;
		event.Type = type;
		event.Position = position;
		event.Strength = std::clamp(strength, 0.f, 1.f);
		g_Events.push_back(event);
	}

	const std::vector<SoundEventData>& Get()
	{
		return g_Events;
	}

	void Clear()
	{
		g_Events.clear();
	}
}
