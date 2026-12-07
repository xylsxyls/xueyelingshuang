#include "CookServerHelper.h"
#include "CStringManager/CStringManagerAPI.h"

bool CookServerHelper::isUtf8Text(const std::string& text)
{
	const unsigned char* data = reinterpret_cast<const unsigned char*>(text.data());
	size_t index = 0;
	while (index < text.size())
	{
		unsigned char ch = data[index];
		if (ch <= 0x7F)
		{
			++index;
		}
		else if ((ch & 0xE0) == 0xC0)
		{
			if (index + 1 >= text.size() || (data[index + 1] & 0xC0) != 0x80 || ch < 0xC2)
			{
				return false;
			}
			index += 2;
		}
		else if ((ch & 0xF0) == 0xE0)
		{
			if (index + 2 >= text.size() || (data[index + 1] & 0xC0) != 0x80 || (data[index + 2] & 0xC0) != 0x80)
			{
				return false;
			}
			if ((ch == 0xE0 && data[index + 1] < 0xA0) || (ch == 0xED && data[index + 1] >= 0xA0))
			{
				return false;
			}
			index += 3;
		}
		else if ((ch & 0xF8) == 0xF0)
		{
			if (index + 3 >= text.size() || (data[index + 1] & 0xC0) != 0x80 || (data[index + 2] & 0xC0) != 0x80 || (data[index + 3] & 0xC0) != 0x80)
			{
				return false;
			}
			if ((ch == 0xF0 && data[index + 1] < 0x90) || (ch == 0xF4 && data[index + 1] >= 0x90) || ch > 0xF4)
			{
				return false;
			}
			index += 4;
		}
		else
		{
			return false;
		}
	}
	return true;
}

std::string CookServerHelper::textToJsonUtf8(const std::string& text)
{
	if (CookServerHelper::isUtf8Text(text))
	{
		return text;
	}
#ifdef _WIN32
	std::string utf8Text = CStringManager::AnsiToUtf8(text);
	return utf8Text.empty() && !text.empty() ? text : utf8Text;
#else
	return text;
#endif
}

std::string CookServerHelper::joinJsonUtf8Text(const std::string& first, const std::string& second)
{
	return CookServerHelper::textToJsonUtf8(first) + CookServerHelper::textToJsonUtf8(second);
}

std::string CookServerHelper::joinJsonUtf8Text(const std::string& first, const std::string& second, const std::string& third)
{
	return CookServerHelper::textToJsonUtf8(first) + CookServerHelper::textToJsonUtf8(second) + CookServerHelper::textToJsonUtf8(third);
}

void CookServerHelper::addString(RapidJsonValue& object, const char* key, const std::string& text)
{
	object.addString(key, CookServerHelper::textToJsonUtf8(text));
}

void CookServerHelper::addString(RapidJsonDocument& object, const char* key, const std::string& text)
{
	object.addString(key, CookServerHelper::textToJsonUtf8(text));
}

void CookServerHelper::addInt(RapidJsonValue& object, const char* key, int32_t number)
{
	object.addInt(key, number);
}

void CookServerHelper::addInt(RapidJsonDocument& object, const char* key, int32_t number)
{
	object.addInt(key, number);
}

void CookServerHelper::addBool(RapidJsonValue& object, const char* key, bool value)
{
	object.addBool(key, value);
}

void CookServerHelper::addBool(RapidJsonDocument& object, const char* key, bool value)
{
	object.addBool(key, value);
}

void CookServerHelper::pushString(RapidJsonValue& array, const std::string& text)
{
	array.pushString(CookServerHelper::textToJsonUtf8(text));
}

void CookServerHelper::addStringArray(RapidJsonValue& object, const char* key, const std::vector<std::string>& values)
{
	RapidJsonValue array;
	array.setArray();
	array.reserve(values.size());
	for (size_t i = 0; i < values.size(); ++i)
	{
		CookServerHelper::pushString(array, values[i]);
	}
	object.addValue(key, array);
}