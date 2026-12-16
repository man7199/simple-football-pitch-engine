#include "ai/Perception.h"

#include <algorithm>
#include <cmath>

namespace ge::ai
{
	namespace
	{
		DirectX::XMFLOAT3 Lerp(const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b, float t)
		{
			return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t };
		}
	}

	// ---------------------------------------------------------------------------------------------
	// StimulusHistory
	// ---------------------------------------------------------------------------------------------

	void StimulusHistory::Push(double time, const std::vector<Stimulus>& stimuli)
	{
		// Time went backwards (a restart): the old frames are meaningless.
		if (!m_Frames.empty() && time < m_Frames.back().Time)
		{
			m_Frames.clear();
		}
		m_Frames.push_back({ time, stimuli });
		while (m_Frames.size() > 2 && m_Frames.front().Time < time - kKeepSeconds)
		{
			m_Frames.pop_front();
		}
	}

	const Stimulus* StimulusHistory::FindIn(const Frame& frame, uint32_t id)
	{
		for (const Stimulus& stimulus : frame.Stimuli)
		{
			if (stimulus.Id == id)
			{
				return &stimulus;
			}
		}
		return nullptr;
	}

	bool StimulusHistory::Sample(double time, uint32_t id, Stimulus& out) const
	{
		if (m_Frames.empty())
		{
			return false;
		}
		// Older than we keep: the oldest we have. Newer than the newest: the newest.
		if (time <= m_Frames.front().Time)
		{
			const Stimulus* found = FindIn(m_Frames.front(), id);
			if (found != nullptr)
			{
				out = *found;
			}
			return found != nullptr;
		}
		if (time >= m_Frames.back().Time)
		{
			const Stimulus* found = FindIn(m_Frames.back(), id);
			if (found != nullptr)
			{
				out = *found;
			}
			return found != nullptr;
		}

		// The two snapshots either side of that time (binary search: they are in time order).
		size_t low = 0;
		size_t high = m_Frames.size() - 1;
		while (high - low > 1)
		{
			const size_t middle = (low + high) / 2;
			if (m_Frames[middle].Time <= time)
			{
				low = middle;
			}
			else
			{
				high = middle;
			}
		}
		const Frame& before = m_Frames[low];
		const Frame& after = m_Frames[high];
		const Stimulus* a = FindIn(before, id);
		const Stimulus* b = FindIn(after, id);
		if (a == nullptr || b == nullptr)
		{
			const Stimulus* either = a != nullptr ? a : b;
			if (either != nullptr)
			{
				out = *either;
			}
			return either != nullptr;
		}
		const float t = (float)((time - before.Time) / std::max(after.Time - before.Time, 1e-6));
		out = *b;
		out.Position = Lerp(a->Position, b->Position, t);
		out.Velocity = Lerp(a->Velocity, b->Velocity, t);
		out.Yaw = t < 0.5f ? a->Yaw : b->Yaw;	// angles do not interpolate linearly across +-180
		return true;
	}

	// ---------------------------------------------------------------------------------------------
	// Perception
	// ---------------------------------------------------------------------------------------------

	bool Perception::CanSee(const DirectX::XMFLOAT3& eye, float lookYaw, const DirectX::XMFLOAT3& point) const
	{
		const float dx = point.x - eye.x;
		const float dy = point.y - eye.y;
		const float distance = std::hypot(dx, dy);	// on the ground: heights do not hide anything on a pitch
		if (distance <= Settings.NearSenseRadius)
		{
			return true;
		}
		if (distance > Settings.VisionRange)
		{
			return false;
		}
		const float yaw = DirectX::XMConvertToRadians(lookYaw);
		const float cosine = (dx * std::cos(yaw) + dy * std::sin(yaw)) / distance;
		return cosine >= std::cos(DirectX::XMConvertToRadians(Settings.VisionHalfAngle));
	}

	void Perception::Update(const StimulusHistory& history, double now, const DirectX::XMFLOAT3& eye, float lookYaw, uint32_t selfId)
	{
		m_Eye = eye;
		m_LookYaw = lookYaw;
		for (KnownStimulus& known : m_Known)
		{
			known.Visible = false;
		}

		const std::vector<Stimulus>* current = history.GetLatest();
		if (current == nullptr)
		{
			return;
		}
		// What exists now, as it looked a reaction time ago.
		const double seenTime = now - (double)Settings.ReactionTime;
		for (const Stimulus& present : *current)
		{
			if (present.Id == selfId)
			{
				continue;
			}
			Stimulus past;
			if (!history.Sample(seenTime, present.Id, past) || !CanSee(eye, lookYaw, past.Position))
			{
				continue;
			}

			KnownStimulus* known = nullptr;
			for (KnownStimulus& candidate : m_Known)
			{
				if (candidate.Id == present.Id)
				{
					known = &candidate;
					break;
				}
			}
			if (known == nullptr)
			{
				m_Known.push_back({});
				known = &m_Known.back();
				known->Id = present.Id;
			}
			known->Kind = past.Kind;
			known->Position = past.Position;
			known->Velocity = past.Velocity;
			known->Yaw = past.Yaw;
			known->LastSeenTime = now;
			known->Visible = true;
		}
	}

	const KnownStimulus* Perception::Find(uint32_t id) const
	{
		for (const KnownStimulus& known : m_Known)
		{
			if (known.Id == id)
			{
				return &known;
			}
		}
		return nullptr;
	}

	bool Perception::IsAware(uint32_t id, double now, float maxAge) const
	{
		return GetAge(id, now) <= maxAge;
	}

	float Perception::GetAge(uint32_t id, double now) const
	{
		const KnownStimulus* known = Find(id);
		return known != nullptr ? (float)(now - known->LastSeenTime) : 1.0e9f;
	}

	DirectX::XMFLOAT3 Perception::Predict(uint32_t id, double now, float maxExtrapolation) const
	{
		const KnownStimulus* known = Find(id);
		if (known == nullptr)
		{
			return {};
		}
		// The belief is a reaction time old even when "fresh", plus however long since it was seen.
		const float t = std::min((float)(now - known->LastSeenTime) + Settings.ReactionTime, maxExtrapolation);
		return { known->Position.x + known->Velocity.x * t, known->Position.y + known->Velocity.y * t, known->Position.z };
	}
}
