#include "core/Json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ge
{
	// ---------------------------------------------------------------------------------------------
	// Value
	// ---------------------------------------------------------------------------------------------

	JsonValue& JsonValue::operator[](const std::string& key)
	{
		if (m_Type == Type::Null)
		{
			m_Type = Type::Object;
		}
		for (std::pair<std::string, JsonValue>& member : m_Members)
		{
			if (member.first == key)
			{
				return member.second;
			}
		}
		m_Members.emplace_back(key, JsonValue());
		return m_Members.back().second;
	}

	const JsonValue& JsonValue::Get(const std::string& key) const
	{
		static const JsonValue null;
		if (m_Type != Type::Object)
		{
			return null;
		}
		for (const std::pair<std::string, JsonValue>& member : m_Members)
		{
			if (member.first == key)
			{
				return member.second;
			}
		}
		return null;
	}

	bool JsonValue::Has(const std::string& key) const
	{
		return !Get(key).IsNull();
	}

	void JsonValue::Push(JsonValue value)
	{
		if (m_Type == Type::Null)
		{
			m_Type = Type::Array;
		}
		m_Items.push_back(std::move(value));
	}

	const JsonValue& JsonValue::At(size_t index) const
	{
		static const JsonValue null;
		return (m_Type == Type::Array && index < m_Items.size()) ? m_Items[index] : null;
	}

	// ---------------------------------------------------------------------------------------------
	// Writing
	// ---------------------------------------------------------------------------------------------

	namespace
	{
		void WriteString(std::string& out, const std::string& text)
		{
			out += '"';
			for (const char c : text)
			{
				switch (c)
				{
				case '"': out += "\\\""; break;
				case '\\': out += "\\\\"; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\t': out += "\\t"; break;
				default:
					if ((unsigned char)c < 0x20)
					{
						char buffer[8];
						std::snprintf(buffer, sizeof(buffer), "\\u%04x", (unsigned)(unsigned char)c);
						out += buffer;
					}
					else
					{
						out += c;
					}
				}
			}
			out += '"';
		}

		void WriteNumber(std::string& out, double number)
		{
			if (!std::isfinite(number))
			{
				out += "0";	// JSON has no NaN or infinity
				return;
			}
			// Shortest text that reads back as the same float (what settings are stored as).
			char buffer[32];
			if (number == std::floor(number) && std::fabs(number) < 1e15)
			{
				std::snprintf(buffer, sizeof(buffer), "%.0f", number);
			}
			else
			{
				std::snprintf(buffer, sizeof(buffer), "%.9g", number);
				for (int precision = 6; precision < 9; ++precision)
				{
					char shorter[32];
					std::snprintf(shorter, sizeof(shorter), "%.*g", precision, number);
					if ((float)std::strtod(shorter, nullptr) == (float)number)
					{
						std::snprintf(buffer, sizeof(buffer), "%s", shorter);
						break;
					}
				}
			}
			out += buffer;
		}

		bool IsShortNumberArray(const JsonValue& value)
		{
			if (!value.IsArray() || value.Size() > 4)
			{
				return false;
			}
			for (const JsonValue& item : value.GetItems())
			{
				if (!item.IsNumber())
				{
					return false;
				}
			}
			return true;
		}

		void WriteValue(std::string& out, const JsonValue& value, int depth);

		void Indent(std::string& out, int depth)
		{
			out.append((size_t)depth, '\t');
		}

		void WriteValue(std::string& out, const JsonValue& value, int depth)
		{
			switch (value.GetType())
			{
			case JsonValue::Type::Null: out += "null"; break;
			case JsonValue::Type::Bool: out += value.AsBool(false) ? "true" : "false"; break;
			case JsonValue::Type::Number: WriteNumber(out, value.AsDouble(0.0)); break;
			case JsonValue::Type::String: WriteString(out, value.AsString()); break;
			case JsonValue::Type::Array:
				if (value.Size() == 0)
				{
					out += "[]";
				}
				else if (IsShortNumberArray(value))
				{
					out += "[ ";
					for (size_t i = 0; i < value.Size(); ++i)
					{
						if (i > 0)
						{
							out += ", ";
						}
						WriteNumber(out, value.At(i).AsDouble(0.0));
					}
					out += " ]";
				}
				else
				{
					out += "[\n";
					for (size_t i = 0; i < value.Size(); ++i)
					{
						Indent(out, depth + 1);
						WriteValue(out, value.At(i), depth + 1);
						out += (i + 1 < value.Size()) ? ",\n" : "\n";
					}
					Indent(out, depth);
					out += ']';
				}
				break;
			case JsonValue::Type::Object:
				if (value.GetMembers().empty())
				{
					out += "{}";
				}
				else
				{
					out += "{\n";
					const auto& members = value.GetMembers();
					for (size_t i = 0; i < members.size(); ++i)
					{
						Indent(out, depth + 1);
						WriteString(out, members[i].first);
						out += ": ";
						WriteValue(out, members[i].second, depth + 1);
						out += (i + 1 < members.size()) ? ",\n" : "\n";
					}
					Indent(out, depth);
					out += '}';
				}
				break;
			}
		}
	}

	std::string WriteJson(const JsonValue& value)
	{
		std::string out;
		WriteValue(out, value, 0);
		out += '\n';
		return out;
	}

	// ---------------------------------------------------------------------------------------------
	// Parsing: a recursive descent parser over the text
	// ---------------------------------------------------------------------------------------------

	class JsonParser
	{
	public:
		explicit JsonParser(const std::string& text) : m_Text(text) {}

		bool Parse(JsonValue& out, std::string& error)
		{
			SkipSpace();
			if (!ParseValue(out, 0))
			{
				error = m_Error;
				return false;
			}
			SkipSpace();
			if (m_Position != m_Text.size())
			{
				Fail("unexpected text after the end");
				error = m_Error;
				return false;
			}
			return true;
		}

	private:
		bool Fail(const char* message)
		{
			if (m_Error.empty())
			{
				int line = 1;
				int column = 1;
				for (size_t i = 0; i < m_Position && i < m_Text.size(); ++i)
				{
					if (m_Text[i] == '\n')
					{
						++line;
						column = 1;
					}
					else
					{
						++column;
					}
				}
				m_Error = "line " + std::to_string(line) + ", column " + std::to_string(column) + ": " + message;
			}
			return false;
		}

		void SkipSpace()
		{
			while (m_Position < m_Text.size())
			{
				const char c = m_Text[m_Position];
				if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
				{
					++m_Position;
				}
				else
				{
					break;
				}
			}
		}

		bool Match(const char* word)
		{
			const size_t length = std::char_traits<char>::length(word);
			if (m_Text.compare(m_Position, length, word) == 0)
			{
				m_Position += length;
				return true;
			}
			return false;
		}

		bool ParseValue(JsonValue& out, int depth)
		{
			if (depth > 64)
			{
				return Fail("nested too deeply");
			}
			if (m_Position >= m_Text.size())
			{
				return Fail("unexpected end of file");
			}
			const char c = m_Text[m_Position];
			if (c == '{')
			{
				return ParseObject(out, depth);
			}
			if (c == '[')
			{
				return ParseArray(out, depth);
			}
			if (c == '"')
			{
				out = JsonValue(std::string());
				return ParseString(out.m_String);
			}
			if (Match("true"))
			{
				out = JsonValue(true);
				return true;
			}
			if (Match("false"))
			{
				out = JsonValue(false);
				return true;
			}
			if (Match("null"))
			{
				out = JsonValue();
				return true;
			}
			if (c == '-' || (c >= '0' && c <= '9'))
			{
				return ParseNumber(out);
			}
			return Fail("expected a value");
		}

		bool ParseNumber(JsonValue& out)
		{
			const char* start = m_Text.c_str() + m_Position;
			char* end = nullptr;
			const double number = std::strtod(start, &end);
			if (end == start)
			{
				return Fail("bad number");
			}
			m_Position += (size_t)(end - start);
			out = JsonValue(number);
			return true;
		}

		bool ParseString(std::string& out)
		{
			++m_Position;	// opening quote
			while (m_Position < m_Text.size())
			{
				const char c = m_Text[m_Position++];
				if (c == '"')
				{
					return true;
				}
				if (c != '\\')
				{
					out += c;
					continue;
				}
				if (m_Position >= m_Text.size())
				{
					break;
				}
				const char escaped = m_Text[m_Position++];
				switch (escaped)
				{
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u':
				{
					if (m_Position + 4 > m_Text.size())
					{
						return Fail("bad \\u escape");
					}
					const unsigned code = (unsigned)std::strtoul(m_Text.substr(m_Position, 4).c_str(), nullptr, 16);
					m_Position += 4;
					// UTF-8 for the basic plane (no surrogate pairs: the engine writes ASCII).
					if (code < 0x80)
					{
						out += (char)code;
					}
					else if (code < 0x800)
					{
						out += (char)(0xC0 | (code >> 6));
						out += (char)(0x80 | (code & 0x3F));
					}
					else
					{
						out += (char)(0xE0 | (code >> 12));
						out += (char)(0x80 | ((code >> 6) & 0x3F));
						out += (char)(0x80 | (code & 0x3F));
					}
					break;
				}
				default:
					return Fail("bad escape in string");
				}
			}
			return Fail("string not closed");
		}

		bool ParseArray(JsonValue& out, int depth)
		{
			++m_Position;
			out = JsonValue::Array();
			SkipSpace();
			if (m_Position < m_Text.size() && m_Text[m_Position] == ']')
			{
				++m_Position;
				return true;
			}
			for (;;)
			{
				SkipSpace();
				JsonValue item;
				if (!ParseValue(item, depth + 1))
				{
					return false;
				}
				out.m_Items.push_back(std::move(item));
				SkipSpace();
				if (m_Position < m_Text.size() && m_Text[m_Position] == ',')
				{
					++m_Position;
					continue;
				}
				if (m_Position < m_Text.size() && m_Text[m_Position] == ']')
				{
					++m_Position;
					return true;
				}
				return Fail("expected , or ]");
			}
		}

		bool ParseObject(JsonValue& out, int depth)
		{
			++m_Position;
			out = JsonValue::Object();
			SkipSpace();
			if (m_Position < m_Text.size() && m_Text[m_Position] == '}')
			{
				++m_Position;
				return true;
			}
			for (;;)
			{
				SkipSpace();
				if (m_Position >= m_Text.size() || m_Text[m_Position] != '"')
				{
					return Fail("expected a key in quotes");
				}
				std::string key;
				if (!ParseString(key))
				{
					return false;
				}
				SkipSpace();
				if (m_Position >= m_Text.size() || m_Text[m_Position] != ':')
				{
					return Fail("expected :");
				}
				++m_Position;
				SkipSpace();
				JsonValue value;
				if (!ParseValue(value, depth + 1))
				{
					return false;
				}
				out.m_Members.emplace_back(std::move(key), std::move(value));
				SkipSpace();
				if (m_Position < m_Text.size() && m_Text[m_Position] == ',')
				{
					++m_Position;
					continue;
				}
				if (m_Position < m_Text.size() && m_Text[m_Position] == '}')
				{
					++m_Position;
					return true;
				}
				return Fail("expected , or }");
			}
		}

		const std::string& m_Text;
		size_t m_Position = 0;
		std::string m_Error;
	};

	bool ParseJson(const std::string& text, JsonValue& out, std::string& error)
	{
		JsonParser parser(text);
		return parser.Parse(out, error);
	}

	// ---------------------------------------------------------------------------------------------
	// Files
	// ---------------------------------------------------------------------------------------------

	bool SaveJsonFile(const std::string& path, const JsonValue& value)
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

	bool LoadJsonFile(const std::string& path, JsonValue& out, std::string& error)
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
	// Helpers
	// ---------------------------------------------------------------------------------------------

	JsonValue MakeVector(float x, float y, float z)
	{
		JsonValue array = JsonValue::Array();
		array.Push(x);
		array.Push(y);
		array.Push(z);
		return array;
	}

	JsonValue MakeVector(const float* values, int count)
	{
		JsonValue array = JsonValue::Array();
		for (int i = 0; i < count; ++i)
		{
			array.Push(values[i]);
		}
		return array;
	}

	void ReadVector(const JsonValue& value, float* values, int count)
	{
		if (!value.IsArray() || value.Size() != (size_t)count)
		{
			return;
		}
		for (int i = 0; i < count; ++i)
		{
			values[i] = value.At((size_t)i).AsFloat(values[i]);
		}
	}

	void ReadField(const JsonValue& object, const char* key, float& target)
	{
		target = object.Get(key).AsFloat(target);
	}

	void ReadField(const JsonValue& object, const char* key, int& target)
	{
		target = object.Get(key).AsInt(target);
	}

	void ReadField(const JsonValue& object, const char* key, uint32_t& target)
	{
		target = object.Get(key).AsUInt(target);
	}

	void ReadField(const JsonValue& object, const char* key, bool& target)
	{
		target = object.Get(key).AsBool(target);
	}

	void ReadField(const JsonValue& object, const char* key, std::string& target)
	{
		const JsonValue& value = object.Get(key);
		if (value.GetType() == JsonValue::Type::String)
		{
			target = value.AsString();
		}
	}
}
