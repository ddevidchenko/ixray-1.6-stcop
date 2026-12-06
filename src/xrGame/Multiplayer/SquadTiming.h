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

inline constexpr u32 MemberDeathReactionDelay = 2000;

class SquadReactionTiming
{
public:
	SquadReactionTiming() = default;
	explicit SquadReactionTiming(const PerceptionClock& Clock) noexcept : ObservedAt(Clock.Now().Time) {}

	[[nodiscard]] bool Due(const PerceptionClock& Clock, u32 Delay) const noexcept
	{
		return Clock.Elapsed(ObservedAt) >= Delay;
	}

private:
	u64 ObservedAt = 0;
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
	GrenadeReactionTiming() = default;
	explicit GrenadeReactionTiming(const PerceptionClock& Clock) noexcept : Observation(Clock) {}

	[[nodiscard]] bool Due(const PerceptionClock& Clock, u32 Delay) const noexcept
	{
		return Observation.Due(Clock, Delay);
	}

	// The alarm plays after the grenade's remaining fuse. A disarmed grenade raises no delayed alarm.
	[[nodiscard]] static std::optional<GrenadeAlarmDelay> FriendlyAlarm(std::optional<u32> RemainingFuse) noexcept
	{
		constexpr u32 MinimumOffset = 1000;
		constexpr u32 MaximumOffset = 1500;
		if (!RemainingFuse)
		{
			return std::nullopt;
		}
		const u32 Delay = std::min(*RemainingFuse, (std::numeric_limits<u32>::max)() - MaximumOffset);
		return GrenadeAlarmDelay{Delay + MinimumOffset, Delay + MaximumOffset};
	}

private:
	SquadReactionTiming Observation;
};
}
