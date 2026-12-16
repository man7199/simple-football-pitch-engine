#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ge
{
	/**
	 * A JSON value: null, bool, number, string, array or object. Small and self-contained, for the
	 * engine's save files (scenes, settings). Objects keep their keys in insertion order, so saved files
	 * diff nicely in git.
	 *
	 *   JsonValue root = JsonValue::Object();
	 *   root["name"] = "Football";
	 *   root["radius"] = 11.0;
	 *   std::string text = WriteJson(root);
	 *
	 *   JsonValue loaded;
	 *   std::string error;
	 *   if (ParseJson(text, loaded, error)) { float r = loaded.Get("radius").AsFloat(11.f); }
	 */
	class JsonValue
	{
	public:
		enum class Type : uint8_t
		{
			Null,
			Bool,
			Number,
			String,
			Array,
			Object
		};

		JsonValue() = default;
		JsonValue(bool value) : m_Type(Type::Bool), m_Bool(value) {}
		JsonValue(double value) : m_Type(Type::Number), m_Number(value) {}
		JsonValue(float value) : m_Type(Type::Number), m_Number(value) {}
		JsonValue(int value) : m_Type(Type::Number), m_Number(value) {}
		JsonValue(uint32_t value) : m_Type(Type::Number), m_Number(value) {}
		JsonValue(const char* value) : m_Type(Type::String), m_String(value) {}
		JsonValue(std::string value) : m_Type(Type::String), m_String(std::move(value)) {}

		static JsonValue Object() { JsonValue value; value.m_Type = Type::Object; return value; }
		static JsonValue Array() { JsonValue value; value.m_Type = Type::Array; return value; }

		Type GetType() const { return m_Type; }
		bool IsNull() const { return m_Type == Type::Null; }
		bool IsObject() const { return m_Type == Type::Object; }
		bool IsArray() const { return m_Type == Type::Array; }
		bool IsNumber() const { return m_Type == Type::Number; }

		// ---- Reading: a fallback when the value has another type (an old or hand-edited file) ----
		bool AsBool(bool fallback) const { return m_Type == Type::Bool ? m_Bool : fallback; }
		double AsDouble(double fallback) const { return m_Type == Type::Number ? m_Number : fallback; }
		float AsFloat(float fallback) const { return m_Type == Type::Number ? (float)m_Number : fallback; }
		int AsInt(int fallback) const { return m_Type == Type::Number ? (int)m_Number : fallback; }
		uint32_t AsUInt(uint32_t fallback) const { return m_Type == Type::Number && m_Number >= 0.0 ? (uint32_t)m_Number : fallback; }
		const std::string& AsString() const { return m_String; }

		// ---- Objects ----
		/** The member with that key, created (as null) if missing. Turns a null value into an object. */
		JsonValue& operator[](const std::string& key);
		/** The member with that key, or a shared null value. */
		const JsonValue& Get(const std::string& key) const;
		bool Has(const std::string& key) const;
		const std::vector<std::pair<std::string, JsonValue>>& GetMembers() const { return m_Members; }

		// ---- Arrays ----
		void Push(JsonValue value);
		size_t Size() const { return m_Type == Type::Array ? m_Items.size() : m_Members.size(); }
		const JsonValue& At(size_t index) const;
		const std::vector<JsonValue>& GetItems() const { return m_Items; }

	private:
		friend std::string WriteJson(const JsonValue& value);
		friend class JsonParser;

		Type m_Type = Type::Null;
		bool m_Bool = false;
		double m_Number = 0.0;
		std::string m_String;
		std::vector<JsonValue> m_Items;
		std::vector<std::pair<std::string, JsonValue>> m_Members;
	};

	/** Pretty-printed with tabs, one member per line; short number arrays (vectors, colours) on one line. */
	std::string WriteJson(const JsonValue& value);

	/** Parses text. On failure returns false and says where (line and column) in error. */
	bool ParseJson(const std::string& text, JsonValue& out, std::string& error);

	/** Whole-file helpers. SaveJsonFile creates the folder if needed and writes atomically (temp + rename). */
	bool SaveJsonFile(const std::string& path, const JsonValue& value);
	bool LoadJsonFile(const std::string& path, JsonValue& out, std::string& error);

	// ---- Helpers for the common types of the engine's save files ----
	JsonValue MakeVector(float x, float y, float z);
	JsonValue MakeVector(const float* values, int count);
	/** Reads count numbers from an array into values; leaves values unchanged if the array does not fit. */
	void ReadVector(const JsonValue& value, float* values, int count);

	/** Reads key into target when it exists with the right type: missing keys keep the current value. */
	void ReadField(const JsonValue& object, const char* key, float& target);
	void ReadField(const JsonValue& object, const char* key, int& target);
	void ReadField(const JsonValue& object, const char* key, uint32_t& target);
	void ReadField(const JsonValue& object, const char* key, bool& target);
	void ReadField(const JsonValue& object, const char* key, std::string& target);
}
