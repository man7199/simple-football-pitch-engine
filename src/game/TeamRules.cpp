#include "game/TeamRules.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace ge::football
{
	namespace
	{
		float Dist(const XMFLOAT2& a, const XMFLOAT2& b)
		{
			return std::hypot(a.x - b.x, a.y - b.y);
		}

		XMFLOAT2 Mid(const XMFLOAT2& a, const XMFLOAT2& b)
		{
			return { 0.5f * (a.x + b.x), 0.5f * (a.y + b.y) };
		}

		bool HasMan(const TeamRulesInput& input, const TeamMember& enemy)
		{
			return enemy.Active && enemy.MarkedFriend >= 0 && enemy.MarkedFriend < (int)input.Friends.size()
				&& input.FriendActive[(size_t)enemy.MarkedFriend];
		}

		/** One attack at a time: the attacker already at it keeps going; another one that started stops. */
		void OneAttackAtATime(std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			int keep = -1;
			if (state.Attacker >= 0 && state.Attacker < (int)enemies.size() && enemies[(size_t)state.Attacker].Attacking)
			{
				keep = state.Attacker;
			}
			for (size_t i = 0; i < enemies.size() && keep < 0; ++i)
			{
				if (enemies[i].Attacking)
				{
					keep = (int)i;	// two at once: the first in the team's order goes on (deterministic)
				}
			}
			state.Attacker = keep;
			for (size_t i = 0; i < enemies.size(); ++i)
			{
				TeamMember& enemy = enemies[i];
				enemy.StandDown = enemy.Attacking && (int)i != keep;
				if (enemy.StandDown && !state.WasStoodDown[i])
				{
					++state.Stats.StandDowns;
				}
				state.WasStoodDown[i] = enemy.StandDown;
			}
		}

		/**
		 * Cover the free man: a team-mate whose marker is away (sneaking, tackling) gets the nearest other
		 * marker who is free to help, judged by how far he is from the gap (halfway between his own man
		 * and the free one). He keeps the job until the free man is marked again.
		 */
		void CoverFreeMen(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			const TeamRulesSettings& settings = *input.Settings;
			const size_t friendCount = input.Friends.size();
			std::vector<bool> left(friendCount, false);
			for (const TeamMember& enemy : enemies)
			{
				if (HasMan(input, enemy) && enemy.Attacking)
				{
					left[(size_t)enemy.MarkedFriend] = true;
				}
			}
			// A man still marked by someone at his post is not free.
			for (const TeamMember& enemy : enemies)
			{
				if (HasMan(input, enemy) && !enemy.Attacking)
				{
					left[(size_t)enemy.MarkedFriend] = false;
				}
			}
			auto canCover = [&](size_t i)
			{
				const TeamMember& enemy = enemies[i];
				return HasMan(input, enemy) && !enemy.Attacking && !enemy.Fixed && enemy.CoverFriend < 0;
			};
			for (size_t f = 0; f < friendCount; ++f)
			{
				int& coverer = state.CoverOf[f];
				if (!left[f] || !input.PlayerHasBall || !settings.CoverFreeMan)
				{
					coverer = -1;
					continue;
				}
				// The one already covering him goes on, if he still can.
				if (coverer >= 0 && coverer < (int)enemies.size() && canCover((size_t)coverer))
				{
					enemies[(size_t)coverer].CoverFriend = (int)f;
					continue;
				}
				coverer = -1;
				float best = settings.CoverWithin;
				for (size_t i = 0; i < enemies.size(); ++i)
				{
					if (!canCover(i))
					{
						continue;
					}
					const XMFLOAT2 gap = Mid(input.Friends[(size_t)enemies[i].MarkedFriend], input.Friends[f]);
					const float distance = Dist(enemies[i].Position, gap);
					if (distance < best)
					{
						best = distance;
						coverer = (int)i;
					}
				}
				if (coverer >= 0)
				{
					enemies[(size_t)coverer].CoverFriend = (int)f;
					++state.Stats.Covers;
				}
			}
		}

		/**
		 * Swap marks: two markers whose men have crossed (each nearer the other's man) hand them over,
		 * if it saves them SwapGain of running between them. One swap per look, the best one.
		 */
		void SwapMarks(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			const TeamRulesSettings& settings = *input.Settings;
			if (!settings.SwapMarks || !input.PlayerHasBall || !input.Moving || input.Time < state.NextSwapCheck)
			{
				return;
			}
			state.NextSwapCheck = input.Time + (double)settings.SwapEvery;
			auto free = [&](const TeamMember& enemy) { return HasMan(input, enemy) && !enemy.Attacking && !enemy.Fixed && enemy.CoverFriend < 0; };
			float bestGain = settings.SwapGain;
			int bestA = -1;
			int bestB = -1;
			for (size_t a = 0; a < enemies.size(); ++a)
			{
				for (size_t b = a + 1; b < enemies.size(); ++b)
				{
					if (!free(enemies[a]) || !free(enemies[b]))
					{
						continue;
					}
					const XMFLOAT2& manA = input.Friends[(size_t)enemies[a].MarkedFriend];
					const XMFLOAT2& manB = input.Friends[(size_t)enemies[b].MarkedFriend];
					const float now = Dist(enemies[a].Position, manA) + Dist(enemies[b].Position, manB);
					const float swapped = Dist(enemies[a].Position, manB) + Dist(enemies[b].Position, manA);
					if (now - swapped > bestGain)
					{
						bestGain = now - swapped;
						bestA = (int)a;
						bestB = (int)b;
					}
				}
			}
			if (bestA >= 0)
			{
				std::swap(enemies[(size_t)bestA].MarkedFriend, enemies[(size_t)bestB].MarkedFriend);
				++state.Stats.Swaps;
			}
		}
	}

	void ApplyEnemyTeamRules(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
	{
		state.CoverOf.resize(input.Friends.size(), -1);
		state.WasStoodDown.resize(enemies.size(), false);
		for (TeamMember& enemy : enemies)
		{
			enemy.CoverFriend = -1;
			enemy.StandDown = false;
		}
		const TeamRulesSettings& settings = *input.Settings;
		if (settings.OneAttackAtATime)
		{
			OneAttackAtATime(enemies, state);
		}
		else
		{
			state.Attacker = -1;
		}
		CoverFreeMen(input, enemies, state);
		SwapMarks(input, enemies, state);
	}
}
