#include "game/TeamRules.h"

#include <algorithm>
#include <cmath>
#include <tuple>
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

		/**
		 * One attack at a time: the attacker already at it keeps going; another one that started stops.
		 * The one who takes the player on (presser, -1: none) goes before everybody.
		 */
		void OneAttackAtATime(int presser, std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			int keep = presser >= 0 && presser < (int)enemies.size() ? presser : -1;
			if (keep < 0 && state.Attacker >= 0 && state.Attacker < (int)enemies.size() && enemies[(size_t)state.Attacker].Attacking)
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

		/** What an opponent can be given to mark: one man, or two (he stands between them). */
		struct Post
		{
			int Man = -1;		// -1: nobody, he keeps the man he has
			int Other = -1;		// the second one of two
			XMFLOAT2 At = {};
		};

		/** Who takes which post. */
		struct HandOut
		{
			std::vector<int> PostOf;	// per marker
			float Longest = 0.f;		// the most that one of their runs costs (GetRunCost)
			float CutIn = 0.f;			// the most that one of them cuts in (GetCutIn)
		};

		constexpr float kNever = 1.0e30f;

		/**
		 * How far the straight way between two places cuts in, in cm: how much nearer to the player it leads
		 * than either of its ends is. Next to nothing to the next man round him; a lot across the middle,
		 * past him.
		 */
		float GetCutIn(const XMFLOAT2& from, const XMFLOAT2& to, const XMFLOAT2& player)
		{
			const float length = std::max(Dist(from, to), 1.f);
			const XMFLOAT2 way = { (to.x - from.x) / length, (to.y - from.y) / length };
			const float along = std::clamp((player.x - from.x) * way.x + (player.y - from.y) * way.y, 0.f, length);
			const float nearest = Dist({ from.x + way.x * along, from.y + way.y * along }, player);
			return std::max(std::min(Dist(from, player), Dist(to, player)) - nearest, 0.f);
		}

		/** What a run costs an opponent, in cm: its length and twice what it cuts in. */
		float GetRunCost(const XMFLOAT2& from, const XMFLOAT2& to, const XMFLOAT2& player)
		{
			return Dist(from, to) + 2.f * GetCutIn(from, to, player);
		}

		/**
		 * Hands the posts out, one to each of the markers (where they are now; no more of them than posts),
		 * with the smallest sum of the cubes of what the runs cost: two shifts of 15 m, each to the next man
		 * along, go before one run of 20 m. cost[set]: the first markers, one each to the posts in the set
		 * (at most 11 posts, so at most 2048 sets).
		 */
		HandOut ShareOut(const std::vector<Post>& posts, const std::vector<XMFLOAT2>& markers, const XMFLOAT2& player)
		{
			std::vector<float> run(markers.size() * posts.size(), 0.f);
			for (size_t m = 0; m < markers.size(); ++m)
			{
				for (size_t p = 0; p < posts.size(); ++p)
				{
					run[m * posts.size() + p] = posts[p].Man >= 0 ? GetRunCost(markers[m], posts[p].At, player) : 0.f;
				}
			}
			const size_t sets = (size_t)1 << posts.size();
			std::vector<float> cost(sets, kNever);
			std::vector<int> last(sets, -1);	// the post the last of those markers got
			cost[0] = 0.f;
			size_t bestSet = 0;
			float bestCost = kNever;
			for (size_t set = 0; set < sets; ++set)
			{
				if (cost[set] >= kNever)
				{
					continue;
				}
				size_t given = 0;
				for (size_t rest = set; rest != 0; rest &= rest - 1)
				{
					++given;
				}
				if (given == markers.size())
				{
					if (cost[set] < bestCost)
					{
						bestCost = cost[set];
						bestSet = set;
					}
					continue;
				}
				for (size_t p = 0; p < posts.size(); ++p)
				{
					const size_t next = set | ((size_t)1 << p);
					const float length = run[given * posts.size() + p];
					const float sum = cost[set] + length * length * length;
					if (next != set && sum < cost[next])
					{
						cost[next] = sum;
						last[next] = (int)p;
					}
				}
			}
			HandOut out;
			out.PostOf.resize(markers.size(), -1);
			for (size_t m = markers.size(); m-- > 0;)
			{
				const int p = last[bestSet];
				out.PostOf[m] = p;
				if (posts[(size_t)p].Man >= 0)
				{
					out.Longest = std::max(out.Longest, run[m * posts.size() + (size_t)p]);
					out.CutIn = std::max(out.CutIn, GetCutIn(markers[m], posts[(size_t)p].At, player));
				}
				bestSet &= ~((size_t)1 << p);
			}
			return out;
		}

		/** How far a man is off where the player looks, in degrees (0..180). */
		float GetOffView(const TeamRulesInput& input, int man)
		{
			const XMFLOAT2& at = input.Friends[(size_t)man];
			const float look = std::atan2(input.PlayerLook.y, input.PlayerLook.x);
			return XMConvertToDegrees(std::fabs(WrapRadians(std::atan2(at.y - input.Player.y, at.x - input.Player.x) - look)));
		}

		/**
		 * One of them has left his man to take the player on: the others, one fewer than the men, change
		 * men, all at once, each to one near him (ShareOut). Two of the men become one post, stood on their
		 * middle: the one furthest from the player that he does not see, and the one who goes best with him.
		 * That is, the first of these that tells two pairs apart:
		 *   1. nobody has to run past the player for it, to his new man or between the two (one on each side
		 *      of the player is no pair);
		 *   2. both are outside the player's view (PresserSettings::ViewCone), or the least inside it;
		 *   3. the further one of the two is the furthest from the player;
		 *   4. the other one is far from the player as well, and near him, and the longest run is short.
		 * Thieves on their man (Fixed) stay.
		 */
		void ChangeMenForPresser(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			std::vector<int> men;
			for (const int man : input.PressMen)
			{
				if (man >= 0 && man < (int)input.Friends.size() && input.FriendActive[(size_t)man] && std::find(men.begin(), men.end(), man) == men.end())
				{
					men.push_back(man);
				}
			}
			std::vector<int> markers;
			for (size_t i = 0; i < enemies.size(); ++i)
			{
				const TeamMember& enemy = enemies[i];
				if (!enemy.Active || (int)i == input.Presser)
				{
					continue;
				}
				if (enemy.Fixed)
				{
					men.erase(std::remove(men.begin(), men.end(), enemy.MarkedFriend), men.end());
					continue;
				}
				markers.push_back((int)i);
			}
			if (markers.empty() || men.empty())
			{
				return;
			}

			// The posts, two of the men as one (a and b: which; the same number: nobody has to mark two).
			const auto getPosts = [&](size_t a, size_t b)
			{
				std::vector<Post> posts;
				if (a != b)
				{
					posts.push_back({ men[a], men[b], Mid(input.Friends[(size_t)men[a]], input.Friends[(size_t)men[b]]) });
				}
				for (size_t m = 0; m < men.size(); ++m)
				{
					if (a == b || (m != a && m != b))
					{
						posts.push_back({ men[m], -1, input.Friends[(size_t)men[m]] });
					}
				}
				while (posts.size() < markers.size())
				{
					posts.push_back({});	// more of them than posts: somebody keeps the man he has
				}
				return posts;
			};
			std::vector<XMFLOAT2> from;
			for (const int marker : markers)
			{
				from.push_back(enemies[(size_t)marker].Position);
			}

			std::vector<Post> posts;
			HandOut out;
			if (men.size() <= markers.size())
			{
				posts = getPosts(0, 0);
				out = ShareOut(posts, from, input.Player);
			}
			else
			{
				constexpr float kPast = 500.f;	// cm: a way that cuts in further than this leads past the player
				const auto inView = [&](int man) { return std::max(0.5f * input.Press->ViewCone - GetOffView(input, man), 0.f); };
				// How bad a pair is, in the order above. The least counts.
				using Bad = std::tuple<float, float, float, float>;
				Bad best = { kNever, kNever, kNever, kNever };
				for (size_t a = 0; a < men.size(); ++a)
				{
					for (size_t b = a + 1; b < men.size(); ++b)
					{
						const XMFLOAT2& at = input.Friends[(size_t)men[a]];
						const XMFLOAT2& other = input.Friends[(size_t)men[b]];
						const std::pair<float, float> away = std::minmax({ Dist(at, input.Player), Dist(other, input.Player) });
						Bad bad = { std::max(GetCutIn(at, other, input.Player) - kPast, 0.f), inView(men[a]) + inView(men[b]), -away.second, Dist(at, other) - away.first };
						if (bad >= best)
						{
							continue;	// the runs only make it worse
						}
						std::vector<Post> tryPosts = getPosts(a, b);
						HandOut tryOut = ShareOut(tryPosts, from, input.Player);
						std::get<0>(bad) = std::max(std::get<0>(bad), tryOut.CutIn - kPast);
						std::get<3>(bad) += tryOut.Longest;
						if (bad < best)
						{
							best = bad;
							posts = std::move(tryPosts);
							out = std::move(tryOut);
						}
					}
				}
			}
			for (size_t m = 0; m < markers.size(); ++m)
			{
				const Post& post = posts[(size_t)out.PostOf[m]];
				if (post.Man >= 0)
				{
					enemies[(size_t)markers[m]].MarkedFriend = post.Man;
				}
				if (post.Other >= 0)
				{
					state.TwoMen = markers[m];
					state.ManA = post.Man;
					state.ManB = post.Other;
				}
			}
			++state.Stats.Shifts;
		}

		/**
		 * How many opponents (but except) are near the pass to a man: seen from the player at most
		 * LaneAngle off it, and at most LaneDistance from its line (from him to the man).
		 */
		int CountNearPass(const TeamRulesInput& input, const std::vector<TeamMember>& enemies, int man, int except)
		{
			const XMFLOAT2& to = input.Friends[(size_t)man];
			const XMFLOAT2 pass = { to.x - input.Player.x, to.y - input.Player.y };
			const float length = std::max(std::hypot(pass.x, pass.y), 1.f);
			int count = 0;
			for (size_t i = 0; i < enemies.size(); ++i)
			{
				if (!enemies[i].Active || (int)i == except)
				{
					continue;
				}
				const XMFLOAT2 at = { enemies[i].Position.x - input.Player.x, enemies[i].Position.y - input.Player.y };
				const float off = std::fabs(WrapRadians(std::atan2(at.y, at.x) - std::atan2(pass.y, pass.x)));
				const float along = std::clamp((at.x * pass.x + at.y * pass.y) / length, 0.f, length);
				const float away = std::hypot(at.x - pass.x / length * along, at.y - pass.y / length * along);
				count += off <= XMConvertToRadians(input.Press->LaneAngle) && away <= input.Press->LaneDistance ? 1 : 0;
			}
			return count;
		}

		/**
		 * One opponent takes the player on: the others have changed men (once, when he set off), and the
		 * one with two stands between them, Lean of the way to the one who needs him more: fewer
		 * opponents near the pass to him; the same number, the one the player looks nearer to.
		 */
		void MarkForPresser(const TeamRulesInput& input, std::vector<TeamMember>& enemies, TeamRulesState& state)
		{
			if (state.ShiftedFor != input.Presser)
			{
				state.ShiftedFor = input.Presser;
				state.TwoMen = -1;
				state.NextLean = 0.0;
				ChangeMenForPresser(input, enemies, state);
			}
			std::fill(state.GapOf.begin(), state.GapOf.end(), std::pair<int, int>{ -1, -1 });
			state.Covering = false;
			if (state.TwoMen < 0 || (!input.PlayerHasBall && !input.Returning))
			{
				return;
			}
			TeamMember& marker = enemies[(size_t)state.TwoMen];
			if (!marker.Active || marker.Attacking || !input.FriendActive[(size_t)state.ManA] || !input.FriendActive[(size_t)state.ManB])
			{
				return;
			}
			if (input.Time >= state.NextLean)
			{
				state.NextLean = input.Time + (double)input.Press->LeanEvery;
				state.CrowdA = CountNearPass(input, enemies, state.ManA, state.TwoMen);
				state.CrowdB = CountNearPass(input, enemies, state.ManB, state.TwoMen);
				if (state.CrowdA != state.CrowdB)
				{
					state.Toward = state.CrowdA < state.CrowdB ? state.ManA : state.ManB;
				}
				else
				{
					state.Toward = GetOffView(input, state.ManA) <= GetOffView(input, state.ManB) ? state.ManA : state.ManB;
				}
			}
			const bool towardA = state.Toward == state.ManA;
			const int other = towardA ? state.ManB : state.ManA;
			const XMFLOAT2& to = input.Friends[(size_t)state.Toward];
			const XMFLOAT2& from = input.Friends[(size_t)other];
			marker.MarkedFriend = state.Toward;
			marker.CoverFriend = state.Toward;
			marker.CoverOther = other;
			marker.CoverCrowd = towardA ? state.CrowdA : state.CrowdB;
			marker.CoverOtherCrowd = towardA ? state.CrowdB : state.CrowdA;
			marker.CoverSpot = { from.x + (to.x - from.x) * input.Press->Lean, from.y + (to.y - from.y) * input.Press->Lean };
		}

		/**
		 * Swap marks: two markers whose men have crossed (each nearer the other's man) hand them over,
		 * if it saves them SwapGain of running between them. One swap per look, the best one. Not if it
		 * leaves one of them a longer run than either has now (GetRunCost): two short ways round the player
		 * would become one across the middle, which is shorter than both together.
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
					const auto run = [&](size_t enemy, const XMFLOAT2& man) { return GetRunCost(enemies[enemy].Position, man, input.Player); };
					if (now - swapped > bestGain && std::max(run(a, manB), run(b, manA)) <= std::max(run(a, manA), run(b, manB)))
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
			enemy.CoverOther = -1;
			enemy.StandDown = false;
		}
		const TeamRulesSettings& settings = *input.Settings;
		if (input.On && settings.OneAttackAtATime)
		{
			OneAttackAtATime(input.Presser, enemies, state);
		}
		else
		{
			state.Attacker = -1;
		}
		const bool shift = input.Presser >= 0 && input.Press != nullptr && input.Press->OthersShift;
		if (shift)
		{
			MarkForPresser(input, enemies, state);
		}
		else
		{
			state.ShiftedFor = -1;
			state.TwoMen = -1;
		}
		if (input.On)
		{
			if (!shift)
			{
				CoverTheGaps(input, enemies, state);
			}
			SwitchOnCross(input, enemies, state);
			SwapMarks(input, enemies, state);
		}
	}
}
