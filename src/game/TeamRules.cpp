#include "game/TeamRules.h"

#include <algorithm>
#include <cmath>
#include <utility>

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

		float WrapRadians(float angle)
		{
			while (angle > XM_PI) angle -= XM_2PI;
			while (angle < -XM_PI) angle += XM_2PI;
			return angle;
		}

		/**
		 * Cover the gaps: while one opponent is away attacking, every other one (but a fixed thief) takes
		 * a gap between two neighbouring team-mates round the player. The team-mates in order of their
		 * angle round him, the ring broken at its widest gap: n team-mates, n-1 gaps. x is the team-mate
		 * nearest straight behind the player's view. A gap on x's one side leans to its team-mate away
		 * from x, on the other side the same: GapLean off its middle, x GapLeanFalloff per gap further
		 * from x. Each keeps the gap he had while it is still one; the rest go nearest first.
		 */
		void CoverTheGaps(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			const TeamRulesSettings& settings = *input.Settings;
			state.GapOf.resize(enemies.size(), { -1, -1 });
			bool attack = false;
			for (const TeamMember& enemy : enemies)
			{
				attack |= enemy.Active && enemy.Attacking && !enemy.StandDown;
			}
			struct Around
			{
				int Friend;
				float Angle;
			};
			std::vector<Around> around;
			for (size_t f = 0; f < input.Friends.size(); ++f)
			{
				if (input.FriendActive[f])
				{
					const XMFLOAT2& at = input.Friends[f];
					around.push_back({ (int)f, std::atan2(at.y - input.Player.y, at.x - input.Player.x) });
				}
			}
			if (!settings.CoverFreeMan || !input.PlayerHasBall || !attack || around.size() < 2)
			{
				std::fill(state.GapOf.begin(), state.GapOf.end(), std::pair<int, int>{ -1, -1 });
				state.Covering = false;
				return;
			}
			std::sort(around.begin(), around.end(), [](const Around& a, const Around& b) { return a.Angle < b.Angle; });
			// The ring, broken at its widest gap (no one covers that one).
			const size_t n = around.size();
			size_t widest = 0;
			float widestAngle = -1.f;
			for (size_t k = 0; k < n; ++k)
			{
				const size_t next = (k + 1) % n;
				float gap = around[next].Angle - around[k].Angle;
				if (next == 0)
				{
					gap += XM_2PI;
				}
				if (gap > widestAngle)
				{
					widestAngle = gap;
					widest = k;
				}
			}
			std::vector<Around> order;
			for (size_t k = 0; k < n; ++k)
			{
				order.push_back(around[(widest + 1 + k) % n]);
			}
			// x: the team-mate nearest straight behind the player's view.
			const float back = std::atan2(-input.PlayerLook.y, -input.PlayerLook.x);
			size_t x = 0;
			for (size_t k = 1; k < n; ++k)
			{
				if (std::fabs(WrapRadians(order[k].Angle - back)) < std::fabs(WrapRadians(order[x].Angle - back)))
				{
					x = k;
				}
			}
			// The gaps and where each is covered from.
			struct Gap
			{
				int A, B;		// team-mates
				int Toward;		// the one it leans to
				XMFLOAT2 Spot;
				bool Taken = false;
			};
			std::vector<Gap> gaps;
			for (size_t g = 0; g + 1 < n; ++g)
			{
				Gap gap;
				gap.A = order[g].Friend;
				gap.B = order[g + 1].Friend;
				const bool before = g < x;	// on x's one side: lean back towards the start of the order
				gap.Toward = before ? gap.A : gap.B;
				const int other = before ? gap.B : gap.A;
				const int steps = before ? (int)(x - 1 - g) : (int)(g - x);
				const XMFLOAT2& to = input.Friends[(size_t)gap.Toward];
				const XMFLOAT2& from = input.Friends[(size_t)other];
				const float length = std::max(Dist(to, from), 1.f);
				const float lean = std::min(settings.GapLean * std::pow(settings.GapLeanFalloff, (float)steps), std::max(length * 0.5f - 100.f, 0.f));
				const XMFLOAT2 middle = Mid(to, from);
				gap.Spot = { middle.x + (to.x - from.x) / length * lean, middle.y + (to.y - from.y) / length * lean };
				gaps.push_back(gap);
			}
			// Who covers: everyone at his post (not attacking, not a thief keeping his man).
			std::vector<int> gapOf(enemies.size(), -1);
			auto helps = [&](size_t i) { return enemies[i].Active && !enemies[i].Attacking && !enemies[i].Fixed; };
			for (size_t i = 0; i < enemies.size(); ++i)
			{
				const std::pair<int, int> had = state.GapOf[i];
				if (!helps(i) || had.first < 0)
				{
					continue;
				}
				for (size_t g = 0; g < gaps.size(); ++g)
				{
					const bool same = (gaps[g].A == had.first && gaps[g].B == had.second) || (gaps[g].A == had.second && gaps[g].B == had.first);
					if (same && !gaps[g].Taken)
					{
						gaps[g].Taken = true;
						gapOf[i] = (int)g;
						break;
					}
				}
			}
			for (;;)
			{
				float best = 1.0e30f;
				int bestEnemy = -1;
				int bestGap = -1;
				for (size_t i = 0; i < enemies.size(); ++i)
				{
					if (!helps(i) || gapOf[i] >= 0)
					{
						continue;
					}
					for (size_t g = 0; g < gaps.size(); ++g)
					{
						const float distance = gaps[g].Taken ? 1.0e30f : Dist(enemies[i].Position, gaps[g].Spot);
						if (distance < best)
						{
							best = distance;
							bestEnemy = (int)i;
							bestGap = (int)g;
						}
					}
				}
				if (bestEnemy < 0)
				{
					break;
				}
				gaps[(size_t)bestGap].Taken = true;
				gapOf[(size_t)bestEnemy] = bestGap;
			}
			for (size_t i = 0; i < enemies.size(); ++i)
			{
				if (gapOf[i] < 0)
				{
					state.GapOf[i] = { -1, -1 };
					continue;
				}
				const Gap& gap = gaps[(size_t)gapOf[i]];
				enemies[i].CoverFriend = gap.Toward;
				enemies[i].CoverSpot = gap.Spot;
				state.GapOf[i] = { gap.A, gap.B };
			}
			if (!state.Covering)
			{
				++state.Stats.Covers;
			}
			state.Covering = true;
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
			auto free = [&](const TeamMember& enemy) { return HasMan(input, enemy) && !enemy.Attacking && !enemy.Fixed && enemy.CoverFriend < 0 && !enemy.Hold; };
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

	namespace
	{
		/**
		 * Switch on cross: two markers within SwitchWithin of each other whose men are on a crossing run
		 * together swap men, once for that run. Then both hold their ground (stand where they were) until
		 * the new man comes within HoldUntilWithin, or the run ends; then they mark as usual.
		 */
		void SwitchOnCross(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			const TeamRulesSettings& settings = *input.Settings;
			state.Holding.resize(enemies.size(), false);
			state.HoldSpot.resize(enemies.size(), XMFLOAT2{ 0.f, 0.f });
			auto crossing = [&](int a, int b)
			{
				return a >= 0 && b >= 0 && (size_t)a < input.FriendCrossWith.size() && (size_t)b < input.FriendCrossWith.size()
					&& input.FriendCrossWith[(size_t)a] == b && input.FriendCrossWith[(size_t)b] == a;
			};
			// A crossing run over: its switch is done with.
			state.Switched.erase(std::remove_if(state.Switched.begin(), state.Switched.end(), [&](const std::pair<int, int>& men)
			{
				return !crossing(men.first, men.second);
			}), state.Switched.end());
			const bool on = settings.SwitchOnCross && input.PlayerHasBall && input.Moving;
			// Holding: until the new man is near, his run is over, or he is needed elsewhere.
			for (size_t i = 0; i < enemies.size(); ++i)
			{
				if (!state.Holding[i])
				{
					continue;
				}
				const TeamMember& enemy = enemies[i];
				const int man = enemy.MarkedFriend;
				const bool running = man >= 0 && (size_t)man < input.FriendCrossWith.size() && input.FriendCrossWith[(size_t)man] >= 0;
				if (!on || !HasMan(input, enemy) || enemy.Attacking || enemy.CoverFriend >= 0 || !running
					|| Dist(input.Friends[(size_t)man], state.HoldSpot[i]) <= settings.HoldUntilWithin)
				{
					state.Holding[i] = false;
				}
			}
			if (on)
			{
				auto free = [&](size_t i) { return HasMan(input, enemies[i]) && !enemies[i].Attacking && !enemies[i].Fixed && enemies[i].CoverFriend < 0 && !state.Holding[i]; };
				for (size_t a = 0; a < enemies.size(); ++a)
				{
					for (size_t b = a + 1; b < enemies.size(); ++b)
					{
						if (!free(a) || !free(b))
						{
							continue;
						}
						const int manA = enemies[a].MarkedFriend;
						const int manB = enemies[b].MarkedFriend;
						const std::pair<int, int> men = { std::min(manA, manB), std::max(manA, manB) };
						if (!crossing(manA, manB) || Dist(enemies[a].Position, enemies[b].Position) > settings.SwitchWithin
							|| std::find(state.Switched.begin(), state.Switched.end(), men) != state.Switched.end())
						{
							continue;
						}
						std::swap(enemies[a].MarkedFriend, enemies[b].MarkedFriend);
						state.Switched.push_back(men);
						state.Holding[a] = state.Holding[b] = true;
						state.HoldSpot[a] = enemies[a].Position;
						state.HoldSpot[b] = enemies[b].Position;
						++state.Stats.Swaps;
					}
				}
			}
			for (size_t i = 0; i < enemies.size(); ++i)
			{
				enemies[i].Hold = state.Holding[i];
				enemies[i].HoldSpot = state.HoldSpot[i];
			}
		}
	}

	void ApplyEnemyTeamRules(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
	{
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
		CoverTheGaps(input, enemies, state);
		SwitchOnCross(input, enemies, state);
		SwapMarks(input, enemies, state);
	}
}
