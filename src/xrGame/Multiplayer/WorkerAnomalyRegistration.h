#pragma once

#include "WorkerObjectLifetime.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

namespace Multiplayer
{
template <class State, class Current, class Read>
[[nodiscard]] u32 RegisterWorkerAnomalyZones(State& Owner, xr_span<const WorkerObjectLifetime> Zones, Current IsCurrent, Read ReadDefinition)
{
	u32 Registered = 0;
	for (const auto& Life : Zones)
	{
		if (!Life.IsAssigned() || !IsCurrent(Life) || Owner.Status(Life))
		{
			continue;
		}
		auto Definition = ReadDefinition(Life);
		if (Definition && Owner.RegisterZone(Life, std::move(*Definition), 0))
		{
			++Registered;
		}
	}
	return Registered;
}
}
