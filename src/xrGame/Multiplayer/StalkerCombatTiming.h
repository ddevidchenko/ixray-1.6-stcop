#pragma once

#include "PerceptionClock.h"

namespace Multiplayer
{
[[nodiscard]] inline bool LookOutPostureChangeDue(const PerceptionClock& Clock, u64 LastChange) noexcept
{
	constexpr u32 Interval = 5000;
	return Clock.Elapsed(LastChange) >= Interval;
}

[[nodiscard]] inline bool GrenadeCooldownElapsed(const PerceptionClock& Clock, u64 LastThrow, u32 Interval) noexcept
{
	return Clock.Elapsed(LastThrow) > Interval;
}
}

