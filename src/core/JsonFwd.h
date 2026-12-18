#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace ge
{
	/**
	 * The engine's JSON type: nlohmann/json (from vcpkg, see vcpkg.json), set up for save files.
	 *  - ordered_map: objects keep their keys in the order they were written, so saved files diff
	 *    nicely in git (the default nlohmann::json sorts them).
	 *  - float numbers: the engine's settings are floats, so 0.1f is written as 0.1 (stored as double
	 *    it would come out as 0.10000000149011612).
	 * This header only declares the type; include core/Json.h to use it.
	 */
	using Json = nlohmann::basic_json<nlohmann::ordered_map, std::vector, std::string, bool, std::int64_t, std::uint64_t, float>;
}
