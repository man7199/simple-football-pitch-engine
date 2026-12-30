#pragma once

#include <DirectXMath.h>
#include <functional>
#include <vector>

namespace ge::football
{
	/** The three lines of the team in front of the goalkeeper. */
	enum class Line
	{
		Defence,
		Midfield,
		Attack
	};
	constexpr int kLineCount = 3;

	/** One place in the 4-3-3: four defenders, three midfielders, three forwards (no goalkeeper). */
	struct FormationPlace
	{
		const char* Short;
		const char* Name;
		Line InLine;
		DirectX::XMFLOAT2 At;	// cm on the pitch: +X the way the team attacks, +Y to its right
	};
	constexpr int kFormationPlaces = 10;
	constexpr int kDefaultPlace = 5;	// CM

	/** index is clamped to 0 .. kFormationPlaces - 1. */
	const FormationPlace& GetFormationPlace(int index);

	/**
	 * How many of count team-mates stand in each line when the player has a place in playerLine. The
	 * nearer the line, the more of them: of six, three in his own line, two in the next and one in the
	 * furthest. A line without that much room (a midfielder has only two others beside him) hands the
	 * rest to the nearest line with room. At most kFormationPlaces - 1 in all.
	 */
	std::vector<int> CountTeamMatesPerLine(Line playerLine, int count);

	/**
	 * The places count team-mates take, in random order. keptPlace (-1: none) is filled already, by the
	 * team-mate who keeps his place: he is counted among count, and his place is not in the result.
	 * randomInt(low, high) is inclusive.
	 */
	std::vector<int> PickTeamMatePlaces(int playerPlace, int count, int keptPlace, const std::function<int(int, int)>& randomInt);
}
