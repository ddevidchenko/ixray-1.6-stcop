#pragma once

#include "PerceptionClock.h"

#include <algorithm>
#include <limits>
#include <optional>

namespace Multiplayer
{
class WorkerStalkerPlanningClock
{
public:
	[[nodiscard]] std::optional<u32> TryBegin(const AuthoritativeMap& Authority, const PerceptionClock& Clock) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		const auto Now = Clock.SimulationTime();
		if (!Phase || Phase->Phase != TickPhase::Decisions || !Now || *Now <= LastTurn)
		{
			return std::nullopt;
		}

		const u64 Elapsed = LastTurn ? Clock.Elapsed(LastTurn) : WorkerFixedTickDriver::TickMilliseconds;
		LastTurn = *Now;
		return static_cast<u32>(std::min<u64>(Elapsed, (std::numeric_limits<u32>::max)()));
	}

private:
	u64 LastTurn = 0;
};
}
