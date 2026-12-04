#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ArchiveSelection
{
inline std::optional<std::string> NormalizePath(std::string_view Path)
{
	std::string Normalized;
	Normalized.reserve(Path.size());
	for (const unsigned char Character : Path)
	{
		if (Character < 32 || Character == 127 || std::string_view("<>:\"|?*").find(Character) != std::string_view::npos)
		{
			return {};
		}
		const auto Lower = Character >= 'A' && Character <= 'Z' ? Character + ('a' - 'A') : Character;
		Normalized += Lower == '\\' ? '/' : static_cast<char>(Lower);
	}
	std::string_view Remaining = Normalized;
	for (;;)
	{
		const auto Slash = Remaining.find('/');
		const auto Part = Remaining.substr(0, Slash);
		const auto Stem = Part.substr(0, Part.find('.'));
		if (Part.empty() || Part.ends_with('.') || Part.ends_with(' ') ||
			Stem == "con" || Stem == "prn" || Stem == "aux" || Stem == "nul" ||
			(Stem.size() == 4 && (Stem.starts_with("com") || Stem.starts_with("lpt")) && Stem.back() >= '0' && Stem.back() <= '9'))
		{
			return {};
		}
		if (Slash == std::string_view::npos)
		{
			return Normalized;
		}
		Remaining.remove_prefix(Slash + 1);
	}
}

inline std::optional<std::string> ParseSelector(std::string_view Selector)
{
	const bool Directory = Selector.ends_with('/') || Selector.ends_with('\\');
	if (Directory)
	{
		Selector.remove_suffix(1);
	}
	auto Normalized = NormalizePath(Selector);
	if (Normalized && Directory)
	{
		Normalized->push_back('/');
	}
	return Normalized;
}

inline std::optional<std::string> SelectPath(std::string_view Path, std::span<const std::string> Selectors)
{
	auto Normalized = NormalizePath(Path);
	if (Normalized)
	{
		for (const auto& Selector : Selectors)
		{
			if (Selector.ends_with('/') ? Normalized->starts_with(Selector) : *Normalized == Selector)
			{
				return Normalized;
			}
		}
	}
	return {};
}
} // namespace ArchiveSelection

