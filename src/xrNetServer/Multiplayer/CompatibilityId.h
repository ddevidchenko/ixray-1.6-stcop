#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <charconv>
#include <optional>

namespace Multiplayer::Wire
{
using CompatibilityId = xr_array<u8, 32>;

// The zero ID is reserved for an unconfigured endpoint.
[[nodiscard]] inline std::optional<CompatibilityId> ParseCompatibilityId(xr_string_view Text) noexcept
{
	CompatibilityId Id{};
	if (Text.size() != Id.size() * 2)
	{
		return {};
	}
	for (auto& Byte : Id)
	{
		const auto* End = Text.data() + 2;
		const auto Result = std::from_chars(Text.data(), End, Byte, 16);
		if (Result.ec != std::errc{} || Result.ptr != End)
		{
			return {};
		}
		Text.remove_prefix(2);
	}
	return Id == CompatibilityId{} ? std::nullopt : std::optional(Id);
}
}
