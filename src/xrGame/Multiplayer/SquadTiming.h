#pragma once

#include "PerceptionClock.h"

#include <algorithm>
#include <limits>
#include <optional>

namespace Multiplayer
{
class SquadUpdateTiming
{
public:
	[[nodiscard]] bool TryBegin(const PerceptionClock& Clock) noexcept
	{
		constexpr u32 Interval = 1000;
		if (Clock.Elapsed(LastUpdate) < Interval)
		{
			return false;
		}

		LastUpdate = Clock.Now().Time;
		return true;
	}

private:
	u64 LastUpdate = 0;
};

struct GrenadeAlarmDelay
{
	u32 Minimum;
	u32 Maximum;
	bool operator==(const GrenadeAlarmDelay&) const = default;
};

class GrenadeReactionTiming
{
public:
	static constexpr u32 NoFuseDeadline = (std::numeric_limits<u32>::max)();

	GrenadeReactionTiming() = default;
	GrenadeReactionTiming(const PerceptionClock& Clock, u32 NativeDeadline) noexcept : ObservedAt(Clock.Now().Time)
	{
		// The native fuse provides a duration at observation. The worker ages that estimate on its own clock.
		if (Clock.SimulationTime() && NativeDeadline != NoFuseDeadline)
		{
			WorkerFuseAtObservation = NativeDeadline - std::min(NativeDeadline, Clock.Now().FrameTime);
		}
	}

	[[nodiscard]] bool Due(const PerceptionClock& Clock, u32 Delay) const noexcept
	{
		return Clock.Elapsed(ObservedAt) >= Delay;
	}

	[[nodiscard]] std::optional<GrenadeAlarmDelay> FriendlyAlarm(const PerceptionClock& Clock, u32 NativeDeadline) const noexcept
	{
		constexpr u32 MinimumOffset = 1000;
		constexpr u32 MaximumOffset = 1500;
		if (!Clock.SimulationTime())
		{
			const u32 Remaining = NativeDeadline - std::min(NativeDeadline, Clock.Now().FrameTime);
			return GrenadeAlarmDelay{Remaining + MinimumOffset, Remaining + MaximumOffset};
		}

		if (!WorkerFuseAtObservation || NativeDeadline == NoFuseDeadline)
		{
			return std::nullopt;
		}

		const u64 Elapsed = Clock.Elapsed(ObservedAt);
		const u32 Remaining = *WorkerFuseAtObservation - static_cast<u32>(std::min<u64>(*WorkerFuseAtObservation, Elapsed));
		const u32 Delay = std::min(Remaining, (std::numeric_limits<u32>::max)() - MaximumOffset);
		return GrenadeAlarmDelay{Delay + MinimumOffset, Delay + MaximumOffset};
	}

private:
	u64 ObservedAt = 0;
	std::optional<u32> WorkerFuseAtObservation;
};
}
