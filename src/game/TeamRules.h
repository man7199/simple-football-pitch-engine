#pragma once

#include "game/FootballAi.h"

#include <DirectXMath.h>
#include <vector>

namespace ge::football
{
	/**
	 * The enemy team rules: the opponents' team-level decisions, one layer above each opponent's own
	 * tree. Once a frame, before they think, it looks at the whole team and gives orders: who covers a
	 * man left free, who must stand down, which marks to swap. Each opponent then carries his order
	 * out with his own eyes (the "Cover the free man" branch of his tree, his tackle and sneak checks).
	 *
	 * It plays the team's talk: team-mates know where each other are and what they are doing
	 * (positions are the truth), but each still sees the passer and the men with his own senses.
	 * Single-threaded and deterministic; the opponents' parallel think only reads its orders.
	 */
	struct TeamMember
	{
		bool Active = false;
		DirectX::XMFLOAT2 Position = {};
		int MarkedFriend = -1;		// in: his man; out: swapped if the rules swap marks
		bool Attacking = false;		// sneaking or in a tackle (last frame)
		bool Fixed = false;			// keeps his man (a thief on arms-crossed): no covering, no swapping
		// Out:
		int CoverFriend = -1;
		bool StandDown = false;
	};

	struct TeamRulesStats
	{
		int Covers = 0;				// free men covered (once each time a man is left)
		int StandDowns = 0;			// second attackers told to stop
		int Swaps = 0;				// marks handed over
	};

	/** What the rules remember from frame to frame (reset with every layout). */
	struct TeamRulesState
	{
		std::vector<int> CoverOf;		// per team-mate: the opponent covering him, or -1
		std::vector<bool> WasStoodDown;	// per opponent: told to stand down last frame (counted once)
		int Attacker = -1;				// the one allowed to attack
		double NextSwapCheck = 0.0;
		TeamRulesStats Stats;
	};

	struct TeamRulesInput
	{
		const TeamRulesSettings* Settings = nullptr;
		bool PlayerHasBall = false;		// covers and swaps only then (a pass in play is everyone's own)
		bool Moving = false;			// a level where the bots move (no swapping on standing levels)
		double Time = 0.0;
		DirectX::XMFLOAT2 Player = {};
		std::vector<DirectX::XMFLOAT2> Friends;		// positions (inactive: not in the list's use)
		std::vector<bool> FriendActive;
	};

	/** Applies the rules to the opponents (in order; their orders and swapped marks come back in them). */
	void ApplyEnemyTeamRules(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state);
}
