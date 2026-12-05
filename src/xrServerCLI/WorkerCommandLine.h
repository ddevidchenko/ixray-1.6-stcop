#pragma once

#include <span>
#include <string>
#include <string_view>

namespace DedicatedWorkerCommandLine
{
// The engine scans the command tail for literal option names followed by spaces.
// The owned launch already has parsed arguments, so only quote values with spaces.
inline std::string FromArguments(std::span<const char* const> Arguments)
{
	std::string Tail;
	for (const std::string_view Argument : Arguments)
	{
		if (!Tail.empty())
		{
			Tail += ' ';
		}
		const bool Quoted = Argument.empty() || Argument.find_first_of(" \t") != std::string_view::npos;
		if (Quoted)
		{
			Tail += '"';
		}
		Tail += Argument;
		if (Quoted)
		{
			Tail += '"';
		}
	}
	return Tail;
}
}
