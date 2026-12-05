#pragma once

#include "WorkerCombatScores.h"
#include "WorkerEmissionScheduler.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <cmath>

namespace Multiplayer
{
inline constexpr f32 WorkerEmissionImpactPower = 1.f;

[[nodiscard]] inline bool TakeWorkerEmissionImpact(WorkerEmissionScheduler* Scheduler, u64 Tick, bool ShelterCatalogLoaded) noexcept
{
	return Scheduler && Scheduler->TakeImpact(Tick) && ShelterCatalogLoaded;
}

template <class Sample, class Shelter, class Queue>
[[nodiscard]] bool QueueWorkerEmissionDamage(xr_span<const WorkerCombatant> Residents, Sample SamplePosition, Shelter IsSheltered, Queue QueueDamage)
{
	for (const auto& Life : Residents)
	{
		const auto Position = SamplePosition(Life);
		if (!Position || !std::isfinite(Position->x) || !std::isfinite(Position->y) || !std::isfinite(Position->z) ||
			IsSheltered(*Position))
		{
			continue;
		}
		if (!QueueDamage(Life))
		{
			return false;
		}
	}
	return true;
}
}
