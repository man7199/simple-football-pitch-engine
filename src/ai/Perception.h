#pragma once

#include <DirectXMath.h>
#include <array>
#include <cstdint>
#include <deque>
#include <vector>

namespace ge::ai
{
	/** Something an agent can notice: a player, the ball. Position and velocity in cm and cm/s. */
	struct Stimulus
	{
		uint32_t Id = 0;		// GameObject id
		uint32_t Kind = 0;		// the game's own categories (ball, team-mate, opponent, ...)
		DirectX::XMFLOAT3 Position = {};
		DirectX::XMFLOAT3 Velocity = {};
		float Yaw = 0.f;		// degrees: where it faces or looks (a defender reads a passer's eyes)
	};

	/**
	 * The last couple of seconds of every stimulus, one snapshot per frame. Agents look into the past
	 * with it: an agent with a reaction time of 0.25 s sees the world as it was 0.25 s ago. That is the
	 * simplest honest model of human reaction, and it makes difficulty a number: a sharper opponent
	 * simply lives closer to the present.
	 *
	 * Written once per frame by the game (one thread), then only read while the agents think (any
	 * number of threads), so it needs no locking.
	 */
	class StimulusHistory
	{
	public:
		/** Adds this frame's snapshot; drops snapshots older than kKeepSeconds. */
		void Push(double time, const std::vector<Stimulus>& stimuli);
		void Clear() { m_Frames.clear(); }

		/** The stimulus as it was at that time (interpolated between snapshots). False if it was not there. */
		bool Sample(double time, uint32_t id, Stimulus& out) const;
		/** Every stimulus of the newest snapshot (which ones exist now). */
		const std::vector<Stimulus>* GetLatest() const { return m_Frames.empty() ? nullptr : &m_Frames.back().Stimuli; }
		double GetLatestTime() const { return m_Frames.empty() ? 0.0 : m_Frames.back().Time; }

		static constexpr double kKeepSeconds = 2.0;

	private:
		struct Frame
		{
			double Time = 0.0;
			std::vector<Stimulus> Stimuli;
		};
		static const Stimulus* FindIn(const Frame& frame, uint32_t id);
		std::deque<Frame> m_Frames;
	};

	/** How well an agent senses the world. */
	struct PerceptionSettings
	{
		float VisionHalfAngle = 60.f;	// degrees either side of where the head points
		float VisionRange = 5000.f;		// cm
		float NearSenseRadius = 200.f;	// cm: sensed in any direction this close (hearing, feeling)
		float ReactionTime = 0.25f;		// seconds: how far in the past the agent sees
		float PredictFor = 0.f;			// seconds: how far ahead Guess() carries on the way it saw something moving (0: where last seen)
		float TrailInterval = 0.1f;		// seconds between the sightings it remembers (KnownStimulus::Trail)
		float TrailWindow = 0.5f;		// seconds of sightings its direction is read from
	};

	/** One remembered sighting: where something was, as the agent saw it, and when (its own clock). */
	struct Sighting
	{
		double Time = 0.0;
		DirectX::XMFLOAT3 Position = {};
	};

	/** What an agent believes about one stimulus. Not the truth: what it saw, when it last saw it. */
	struct KnownStimulus
	{
		uint32_t Id = 0;
		uint32_t Kind = 0;
		DirectX::XMFLOAT3 Position = {};	// where it was when last seen
		DirectX::XMFLOAT3 Velocity = {};
		float Yaw = 0.f;
		double LastSeenTime = -1.0e9;		// when (the agent's own clock) it was last in view
		bool Visible = false;				// in view right now (in the delayed picture)

		// The memory: a sighting every TrailInterval while it is in view, newest last. Only what the agent
		// saw: nothing is added while it looks elsewhere. Its direction comes from these (EstimateVelocity).
		static constexpr int kTrailLength = 8;
		std::array<Sighting, kTrailLength> Trail = {};
		int TrailCount = 0;
		// The last time it came back into view after being lost (out of view for kLostAfter or more): how far
		// off the guess was, and how far "where it was last seen" was (cm; -1 before the first time).
		float GuessWasOff = -1.f;
		float LastSeenWasOff = -1.f;
	};

	/**
	 * An agent's senses and memory. Each think it looks at the delayed picture (StimulusHistory sampled
	 * at now - ReactionTime): whatever lies inside its vision cone (from the head, which can turn away
	 * from the body), or very close, is seen, and its belief about it is refreshed. Everything else keeps
	 * the last belief, going stale. So an agent that has not looked at a player for two seconds acts on
	 * where that player was two seconds ago, and has to look again (scan) to catch up.
	 */
	class Perception
	{
	public:
		PerceptionSettings Settings;

		/** eye: head position; lookYaw: degrees, where the head points (0 = +X). */
		void Update(const StimulusHistory& history, double now, const DirectX::XMFLOAT3& eye, float lookYaw, uint32_t selfId);
		void Forget() { m_Known.clear(); }

		const KnownStimulus* Find(uint32_t id) const;
		/** Seen within maxAge seconds. */
		bool IsAware(uint32_t id, double now, float maxAge) const;
		/** Seconds since last seen (a large number if never). */
		float GetAge(uint32_t id, double now) const;
		/** Where it would be now if it kept going as last seen (dead reckoning), for at most maxExtrapolation seconds. */
		DirectX::XMFLOAT3 Predict(uint32_t id, double now, float maxExtrapolation) const;

		/**
		 * Its direction and speed (cm/s) as read from the remembered sightings of the last TrailWindow
		 * (a straight-line fit, so one odd step does not swing it). False with fewer than two: one look
		 * that short shows where it is, not where it is going.
		 */
		bool EstimateVelocity(uint32_t id, DirectX::XMFLOAT3& velocity, int* samples = nullptr) const;
		/**
		 * Where the agent guesses it is now: last seen, carried on the way the sightings show it going, for
		 * at most PredictFor seconds (counting the reaction time: even what it watches it sees late). With
		 * PredictFor 0, or no direction yet, exactly where it was last seen.
		 */
		DirectX::XMFLOAT3 Guess(uint32_t id, double now) const;
		/** How far (cm) it could have gone since it was last seen, at the speed it was seen going: how unsure the agent is. */
		float GetUncertainty(uint32_t id, double now) const;

		/** Out of view this long, then seen again, counts as lost and found (GuessWasOff). */
		static constexpr float kLostAfter = 0.25f;

		/** Is a point in view (cone or near sense) of the eye looking that way? */
		bool CanSee(const DirectX::XMFLOAT3& eye, float lookYaw, const DirectX::XMFLOAT3& point) const;

		const std::vector<KnownStimulus>& GetKnown() const { return m_Known; }
		// Where the senses were last time (the debugger draws the cone from these).
		const DirectX::XMFLOAT3& GetEye() const { return m_Eye; }
		float GetLookYaw() const { return m_LookYaw; }

	private:
		std::vector<KnownStimulus> m_Known;
		DirectX::XMFLOAT3 m_Eye = {};
		float m_LookYaw = 0.f;
	};
}
