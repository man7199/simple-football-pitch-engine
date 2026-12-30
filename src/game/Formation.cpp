#include "game/Formation.h"

#include <algorithm>
#include <cstdlib>

namespace ge::football
{
	namespace
	{
		// A compact team: about 40 m from the defence to the attack. The lines are not quite straight, so
		// that the men of one line do not stand behind each other seen from its end.
		const FormationPlace kPlaces[kFormationPlaces] = {
			{ "LB", "Left back", Line::Defence, { -1800.f, -2300.f } },
			{ "LCB", "Left centre back", Line::Defence, { -2250.f, -800.f } },
			{ "RCB", "Right centre back", Line::Defence, { -2250.f, 800.f } },
			{ "RB", "Right back", Line::Defence, { -1800.f, 2300.f } },
			{ "LM", "Left midfielder", Line::Midfield, { 100.f, -1600.f } },
			{ "CM", "Centre midfielder", Line::Midfield, { -300.f, 0.f } },
			{ "RM", "Right midfielder", Line::Midfield, { 100.f, 1600.f } },
			{ "LW", "Left winger", Line::Attack, { 1800.f, -2100.f } },
			{ "ST", "Striker", Line::Attack, { 2200.f, 0.f } },
			{ "RW", "Right winger", Line::Attack, { 1800.f, 2100.f } },
		};
	}

	const FormationPlace& GetFormationPlace(int index)
	{
		return kPlaces[std::clamp(index, 0, kFormationPlaces - 1)];
	}

	std::vector<int> CountTeamMatesPerLine(Line playerLine, int count)
	{
		int room[kLineCount] = {};
		for (const FormationPlace& place : kPlaces)
		{
			++room[(int)place.InLine];
		}
		--room[(int)playerLine];	// the player's own place

		std::vector<int> counts(kLineCount, 0);
		// The line the given number of lines away with room, the emptier one if there are two; else the
		// nearest to the player with room.
		auto pick = [&](int wanted)
		{
			int best = -1;
			int bestCost = 0;
			for (int line = 0; line < kLineCount; ++line)
			{
				if (counts[(size_t)line] >= room[line])
				{
					continue;
				}
				const int away = std::abs(line - (int)playerLine);
				const int cost = (away == wanted ? 0 : 100 * (away + 1)) + counts[(size_t)line];
				if (best < 0 || cost < bestCost)
				{
					best = line;
					bestCost = cost;
				}
			}
			return best;
		};
		// Three in his line, two in the next, one in the furthest, dealt out so that fewer than six are
		// spread the same way.
		const int order[6] = { 0, 1, 0, 1, 0, 2 };
		for (int i = 0; i < std::min(count, kFormationPlaces - 1); ++i)
		{
			const int line = pick(order[i % 6]);
			if (line >= 0)
			{
				++counts[(size_t)line];
			}
		}
		return counts;
	}

	std::vector<int> PickTeamMatePlaces(int playerPlace, int count, int keptPlace, const std::function<int(int, int)>& randomInt)
	{
		auto shuffle = [&randomInt](std::vector<int>& values)
		{
			for (int i = (int)values.size() - 1; i > 0; --i)
			{
				std::swap(values[(size_t)i], values[(size_t)randomInt(0, i)]);
			}
		};

		std::vector<int> counts = CountTeamMatesPerLine(GetFormationPlace(playerPlace).InLine, count);
		if (keptPlace >= 0)
		{
			// He fills one of his line's places; if the line was to have none, the fullest gives one up.
			int& his = counts[(size_t)GetFormationPlace(keptPlace).InLine];
			if (his > 0)
			{
				--his;
			}
			else
			{
				int& fullest = *std::max_element(counts.begin(), counts.end());
				fullest = std::max(fullest - 1, 0);
			}
		}

		std::vector<int> picked;
		for (int line = 0; line < kLineCount; ++line)
		{
			std::vector<int> open;
			for (int i = 0; i < kFormationPlaces; ++i)
			{
				if ((int)kPlaces[i].InLine == line && i != playerPlace && i != keptPlace)
				{
					open.push_back(i);
				}
			}
			shuffle(open);
			const size_t take = std::min(open.size(), (size_t)std::max(counts[(size_t)line], 0));
			picked.insert(picked.end(), open.begin(), open.begin() + (ptrdiff_t)take);
		}
		shuffle(picked);
		return picked;
	}
}
