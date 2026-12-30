#pragma once

#include "game/Formation.h"

/**
 * Numbers measured on Premier League players, so that the bots differ the way real players do (AI Manager >
 * Premier League data). Group averages only, nobody's own numbers.
 *
 * Top speed (kTopSpeed): the fastest each of the 16 outfield players of one club ran in a match in the season,
 *   38 league matches of 2019/20 and 2020/21, optical tracking. Kavanagh, Di Michele, Oliveira et al., "The
 *   relationships between distances covered above generic and relative speed thresholds by male soccer
 *   players in English Premier League matches across two competitive seasons", Biology of Sport, table 1.
 *   https://cris.unibo.it/retrieve/d470071b-49b1-4069-83a8-4d0cdba56c75/BS_Art_52398-10.pdf
 * Reaction time (kReactionTime): outfield players on a Nike SPARQ Sensory Station. The study tested 49
 *   players of one Premier League club (first team and under-21) and 31 university players, and found no
 *   difference between the two in its eye tests; it does not say which of them this average is of.
 *   Roberts, Strudwick, Bennett, "Visual function of English Premier League soccer players", Science and
 *   Medicine in Football 1(2), 2017, note 2.
 *   https://researchonline.ljmu.ac.uk/id/eprint/6266/
 * The record (kRecordSpeed): 37.38 km/h, the fastest anybody has been measured in the Premier League since it
 *   began to be (2020/21).
 *   https://www.premierleague.com/en/news/4573557/where-does-adama-traore-rank-among-the-fastest-premier-league-players-ever
 */
namespace ge::football::league
{
	/** A quantity measured on a group of players: its mean and its standard deviation. */
	struct Measured
	{
		float Mean;
		float Deviation;
	};

	/** cm/s, by line: defenders, midfielders, forwards. */
	inline constexpr Measured kTopSpeed[kLineCount] = { { 963.f, 35.f }, { 937.f, 43.f }, { 983.f, 32.f } };
	inline constexpr float kAverageTopSpeed = 953.f;	// cm/s, all of them
	inline constexpr float kRecordSpeed = 1038.f;		// cm/s: nobody is faster
	/** Seconds. */
	inline constexpr Measured kReactionTime = { 0.357f, 0.034f };

	/**
	 * The value of a player who is better than rank (0..1) of them: 0.5 the average, 0.9 better than nine in
	 * ten (a normal distribution, cut off at the best and the worst in a hundred). A random rank is a player
	 * picked at random. spread: how much they differ, 1 as measured. Better is faster (GetTopSpeed) and
	 * quicker to react (GetReactionTime).
	 */
	float GetTopSpeed(Line line, float rank, float spread);
	float GetReactionTime(float rank, float spread);
}
