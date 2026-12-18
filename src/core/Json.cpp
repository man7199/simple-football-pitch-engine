#include "core/Json.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

namespace ge
{
	namespace
	{
		const Json& GetNull()
		{
			static const Json null;
			return null;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Text and files
	// ---------------------------------------------------------------------------------------------

	std::string WriteJson(const Json& value)
	{
		// Tabs like the rest of the engine's files; replace (not throw on) text that is not UTF-8, e.g. a
		// Windows path in the local code page.
		return value.dump(1, '\t', false, Json::error_handler_t::replace) + "\n";
	}

	bool ParseJson(const std::string& text, Json& out, std::string& error)
	{
		try
		{
			out = Json::parse(text);
			return true;
		}
		catch (const Json::exception& exception)
		{
			// "[json.exception.parse_error.101] parse error at line 3, column 5: ..."
			error = exception.what();
			out = Json();
			return false;
		}
	}

	bool SaveJsonFile(const std::string& path, const Json& value)
	{
		std::error_code error;
		const std::filesystem::path file(path);
		if (file.has_parent_path())
		{
			std::filesystem::create_directories(file.parent_path(), error);
		}

		// Write next to it first, then replace: a crash mid-write never leaves a half-written save.
		const std::filesystem::path temp = file.string() + ".tmp";
		{
			std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
			if (!stream)
			{
				return false;
			}
			const std::string text = WriteJson(value);
			stream.write(text.data(), (std::streamsize)text.size());
			if (!stream)
			{
				return false;
			}
		}
		std::filesystem::rename(temp, file, error);
		return !error;
	}

	bool LoadJsonFile(const std::string& path, Json& out, std::string& error)
	{
		std::ifstream stream(path, std::ios::binary);
		if (!stream)
		{
			error = "cannot open " + path;
			return false;
		}
		std::stringstream buffer;
		buffer << stream.rdbuf();
		if (!ParseJson(buffer.str(), out, error))
		{
			error = path + ": " + error;
			return false;
		}
		return true;
	}

	// ---------------------------------------------------------------------------------------------
	// Reading
	// ---------------------------------------------------------------------------------------------

	const Json& JsonGet(const Json& object, const char* key)
	{
		if (!object.is_object() || key == nullptr)
		{
			return GetNull();
		}
		const auto found = object.find(key);
		return found != object.end() ? *found : GetNull();
	}

	const Json& JsonGet(const Json& object, const std::string& key)
	{
		return JsonGet(object, key.c_str());
	}

	const Json& JsonAt(const Json& array, size_t index)
	{
		return (array.is_array() && index < array.size()) ? array[index] : GetNull();
	}

	bool JsonBool(const Json& value, bool fallback)
	{
		return value.is_boolean() ? value.get<bool>() : fallback;
	}

	float JsonFloat(const Json& value, float fallback)
	{
		if (!value.is_number())
		{
			return fallback;
		}
		const float number = value.get<float>();
		return std::isfinite(number) ? number : fallback;
	}

	int JsonInt(const Json& value, int fallback)
	{
		if (value.is_number_integer())
		{
			const int64_t number = value.get<int64_t>();
			return (number >= std::numeric_limits<int>::min() && number <= std::numeric_limits<int>::max()) ? (int)number : fallback;
		}
		if (value.is_number_float())
		{
			const float number = value.get<float>();
			return (std::isfinite(number) && std::fabs(number) < 2.0e9f) ? (int)number : fallback;
		}
		return fallback;
	}

	uint32_t JsonUInt(const Json& value, uint32_t fallback)
	{
		if (value.is_number_unsigned())
		{
			const uint64_t number = value.get<uint64_t>();
			return number <= std::numeric_limits<uint32_t>::max() ? (uint32_t)number : fallback;
		}
		if (value.is_number_integer())
		{
			const int64_t number = value.get<int64_t>();
			return (number >= 0 && number <= (int64_t)std::numeric_limits<uint32_t>::max()) ? (uint32_t)number : fallback;
		}
		if (value.is_number_float())
		{
			const float number = value.get<float>();
			return (std::isfinite(number) && number >= 0.f && number < 4.2e9f) ? (uint32_t)number : fallback;
		}
		return fallback;
	}

	const std::string& JsonString(const Json& value)
	{
		static const std::string empty;
		return value.is_string() ? value.get_ref<const std::string&>() : empty;
	}

	const Json& JsonItems(const Json& value)
	{
		static const Json empty = Json::array();
		return value.is_array() ? value : empty;
	}

	// ---------------------------------------------------------------------------------------------
	// Helpers
	// ---------------------------------------------------------------------------------------------

	Json MakeVector(float x, float y, float z)
	{
		return Json::array({ x, y, z });
	}

	Json MakeVector(const float* values, int count)
	{
		Json array = Json::array();
		for (int i = 0; i < count; ++i)
		{
			array.push_back(values[i]);
		}
		return array;
	}

	void ReadVector(const Json& value, float* values, int count)
	{
		if (!value.is_array() || value.size() != (size_t)count)
		{
			return;
		}
		for (int i = 0; i < count; ++i)
		{
			values[i] = JsonFloat(value[(size_t)i], values[i]);
		}
	}

	void ReadField(const Json& object, const char* key, float& target)
	{
		target = JsonFloat(JsonGet(object, key), target);
	}

	void ReadField(const Json& object, const char* key, int& target)
	{
		target = JsonInt(JsonGet(object, key), target);
	}

	void ReadField(const Json& object, const char* key, uint32_t& target)
	{
		target = JsonUInt(JsonGet(object, key), target);
	}

	void ReadField(const Json& object, const char* key, bool& target)
	{
		target = JsonBool(JsonGet(object, key), target);
	}

	void ReadField(const Json& object, const char* key, std::string& target)
	{
		const Json& value = JsonGet(object, key);
		if (value.is_string())
		{
			target = value.get<std::string>();
		}
	}
}
