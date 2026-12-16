#pragma once

#include <Windows.h>

namespace ge
{
	/**
	 * Frame timer based on QueryPerformanceCounter, the most precise clock Windows has.
	 * Call Tick() once per frame; it returns the seconds since the previous Tick().
	 */
	class Timer
	{
	public:
		Timer()
		{
			LARGE_INTEGER frequency;
			QueryPerformanceFrequency(&frequency);
			m_SecondsPerCount = 1.0 / (double)frequency.QuadPart;

			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			m_Start = now.QuadPart;
			m_Last = now.QuadPart;
		}

		/** Seconds since the last call, capped so a breakpoint or a dragged window does not cause a huge step. */
		float Tick()
		{
			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			const double delta = (double)(now.QuadPart - m_Last) * m_SecondsPerCount;
			m_Last = now.QuadPart;
			return (float)(delta < 0.25 ? delta : 0.25);
		}

		/** Seconds since the timer was created. */
		double GetTotalSeconds() const
		{
			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			return (double)(now.QuadPart - m_Start) * m_SecondsPerCount;
		}

	private:
		double m_SecondsPerCount = 0.0;
		long long m_Start = 0;
		long long m_Last = 0;
	};
}
