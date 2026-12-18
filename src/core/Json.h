#pragma once

#include "core/JsonFwd.h"

#include <nlohmann/json.hpp>

namespace ge
{
	// The engine reads and writes its save files (scenes, settings, AI trees) with nlohmann/json; see
	// core/JsonFwd.h for how the Json type is set up. The helpers below are what the save code needs on
	// top of the library: reading never throws, and a missing key or a value of another type (an old or
	// hand-edited file) leaves the default.
	//
	//   Json root = Json::object();
	//   root["name"] = "Football";
	//   root["radius"] = 11.f;
	//   std::string text = WriteJson(root);
	//
	//   Json loaded;
	//   std::string error;
	//   if (ParseJson(text, loaded, error)) { float r = JsonFloat(JsonGet(loaded, "radius"), 11.f); }

	/** Pretty-printed with tabs, one value per line. Text that is not valid UTF-8 is replaced, not thrown. */
	std::string WriteJson(const Json& value);

	/** Parses text. On failure returns false and says where (line and column) in error. Never throws. */
	bool ParseJson(const std::string& text, Json& out, std::string& error);

	/** Whole-file helpers. SaveJsonFile creates the folder if needed and writes atomically (temp + rename). */
	bool SaveJsonFile(const std::string& path, const Json& value);
	bool LoadJsonFile(const std::string& path, Json& out, std::string& error);

	// ---- Reading without exceptions ----

	/** The member with that key, or a shared null value when it is missing or object is not an object. */
	const Json& JsonGet(const Json& object, const char* key);
	const Json& JsonGet(const Json& object, const std::string& key);
	/** Item index of an array, or a shared null value when out of range or not an array. */
	const Json& JsonAt(const Json& array, size_t index);

	bool JsonBool(const Json& value, bool fallback);
	float JsonFloat(const Json& value, float fallback);
	int JsonInt(const Json& value, int fallback);
	uint32_t JsonUInt(const Json& value, uint32_t fallback);
	/** The string, or an empty one when the value is not a string. */
	const std::string& JsonString(const Json& value);
	/** The array itself, or an empty array when the value is not one (safe to loop over). */
	const Json& JsonItems(const Json& value);

	// ---- Helpers for the common types of the engine's save files ----
	Json MakeVector(float x, float y, float z);
	Json MakeVector(const float* values, int count);
	/** Reads count numbers from an array into values; leaves values unchanged if the array does not fit. */
	void ReadVector(const Json& value, float* values, int count);

	/** Reads key into target when it exists with the right type: missing keys keep the current value. */
	void ReadField(const Json& object, const char* key, float& target);
	void ReadField(const Json& object, const char* key, int& target);
	void ReadField(const Json& object, const char* key, uint32_t& target);
	void ReadField(const Json& object, const char* key, bool& target);
	void ReadField(const Json& object, const char* key, std::string& target);
}
