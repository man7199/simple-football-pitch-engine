#pragma once

#include "game/FootballAi.h"

#include <DirectXMath.h>
#include <utility>
#include <vector>

namespace ge::football
{
	/**
	 * The enemy team rules: the opponents' team-level decisions, one layer above each opponent's own
	 * tree. Once a frame, before they think, it looks at the whole team and gives orders: which gap
	 * each covers while one of them is away attacking, who must stand down, which marks to swap. Each
	 * opponent then carries his order out (the "Cover a gap" branch of his tree, his tackle and sneak
	 * checks).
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
		int CoverFriend = -1;		// covering a gap: the team-mate he leans towards (and glances at)
		DirectX::XMFLOAT2 CoverSpot = {};	// ... where he stands
		bool StandDown = false;
		bool Hold = false;			// switched on a crossing run: stands here until his new man comes near
		DirectX::XMFLOAT2 HoldSpot = {};
	};

	struct TeamRulesStats
	{
		int Covers = 0;				// times the team spread out to cover the gaps (once per attack)
		int StandDowns = 0;			// second attackers told to stop
		int Swaps = 0;				// marks handed over (swaps and switches)
	};

	/** What the rules remember from frame to frame (reset with every layout). */
	struct TeamRulesState
	{
		std::vector<std::pair<int, int>> Switched;	// crossing men whose markers switched: once per crossing run
		std::vector<bool> Holding;					// per opponent: holding his ground after a switch ...
		std::vector<DirectX::XMFLOAT2> HoldSpot;	// ... here
		std::vector<std::pair<int, int>> GapOf;	// per opponent: the two team-mates of the gap he covered (-1: none)
		bool Covering = false;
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
		DirectX::XMFLOAT2 PlayerLook = { 1.f, 0.f };	// unit: where the player is looking (his view)
		std::vector<DirectX::XMFLOAT2> Friends;		// positions (inactive: not in the list's use)
		std::vector<bool> FriendActive;
		std::vector<int> FriendCrossWith;			// the team-mate each is on a crossing run with (-1: none)
	};

	/** Applies the rules to the opponents (in order; their orders and swapped marks come back in them). */
	void ApplyEnemyTeamRules(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state);
}
