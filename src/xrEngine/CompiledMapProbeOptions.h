#pragma once

#include "../xrCore/_stl_extensions_nonalloc.h"
#include <optional>

namespace CompiledMapProbe
{
// A present empty value is an invalid request.
inline std::optional<xr_string_view> RequestedMap(xr_string_view CommandLine)
{
	constexpr xr_string_view Flag = "-compiled_map_probe";
	constexpr xr_string_view Assignment = "-compiled_map_probe=";
	constexpr xr_string_view Separators = " \t\r\n";
	std::optional<xr_string_view> Map;
	bool HasGameplayCommand = false;
	for (auto Start = CommandLine.find_first_not_of(Separators); Start != xr_string_view::npos;
		Start = CommandLine.find_first_not_of(Separators, Start))
	{
		auto End = Start;
		bool Quoted = false;
		for (; End < CommandLine.size(); ++End)
		{
			const char Character = CommandLine[End];
			if (Character == '"')
			{
				Quoted = !Quoted;
			}
			else if (!Quoted && Separators.contains(Character))
			{
				break;
			}
		}
		const auto Token = CommandLine.substr(Start, End - Start);
		Start = End;
		HasGameplayCommand |= Token == "-start" || Token == "-load" ||
			Token == "-autotest_cmd" || Token == "-autotest_post_cmd";
		if (Token == Flag || Token.starts_with(Assignment))
		{
			if (Map || Token == Flag)
			{
				return xr_string_view{};
			}
			Map = Token.substr(Assignment.size());
		}
	}
	if (Map)
	{
		constexpr xr_string_view MapCharacters = "abcdefghijklmnopqrstuvwxyz0123456789_-";
		if (HasGameplayCommand || Map->size() > 63 || Map->find_first_not_of(MapCharacters) != xr_string_view::npos)
		{
			return xr_string_view{};
		}
	}
	return Map;
}
}

