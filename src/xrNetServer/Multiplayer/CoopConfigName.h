#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <optional>

namespace Multiplayer::Coop
{
// A non-empty config name of fewer than Capacity characters from Charset. It travels zero-padded in a field of Capacity
// bytes, so the charset must not contain a zero byte.
template <const char* Charset>
class ConfigName
{
public:
	static constexpr std::size_t Capacity = 64;

	[[nodiscard]] static std::optional<ConfigName> Parse(xr_string_view Name) noexcept
	{
		if (Name.empty() || Name.size() >= Capacity || Name.find_first_not_of(Charset) != Name.npos)
		{
			return {};
		}
		ConfigName Parsed;
		std::ranges::copy(Name, Parsed.Bytes.begin());
		return Parsed;
	}

	[[nodiscard]] static std::optional<ConfigName> ParsePadded(xr_span<const u8, Capacity> Field) noexcept
	{
		const auto End = std::ranges::find(Field, u8{0});
		if (!std::ranges::all_of(End, Field.end(), [](u8 Byte) { return Byte == 0; }))
		{
			return {};
		}
		return Parse({reinterpret_cast<const char*>(Field.data()), static_cast<std::size_t>(End - Field.begin())});
	}

	[[nodiscard]] xr_string_view View() const noexcept { return Bytes.data(); }
	bool operator==(const ConfigName&) const = default;

private:
	xr_array<char, Capacity> Bytes{};
};
}
