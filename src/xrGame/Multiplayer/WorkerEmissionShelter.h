#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <cmath>
#include <optional>

namespace Multiplayer::WorkerEmissionShelter
{
[[nodiscard]] constexpr bool Allows(std::optional<xr_string_view> Rule) noexcept
{
	return !Rule || *Rule == "true";
}

template <class MapObjects, class ShelterNames, class Point, class ContainsShape>
[[nodiscard]] bool Contains(MapObjects& Objects, const ShelterNames& Names, const Point& Position, ContainsShape ProbeShape)
{
	if (Names.empty() || !std::isfinite(Position.x) || !std::isfinite(Position.y) || !std::isfinite(Position.z))
	{
		return false;
	}

	const u32 Count = Objects.o_count();
	for (u32 Index = 0; Index < Count; ++Index)
	{
		auto* Object = Objects.o_get_by_iterator(Index);
		if (Names.contains(Object->cName()) && !Object->getDestroy() && Objects.net_Find(Object->ID()) == Object &&
			ProbeShape(*Object, Position))
		{
			return true;
		}
	}
	return false;
}
}
