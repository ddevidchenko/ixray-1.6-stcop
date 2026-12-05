#pragma once

#include "WorkerFixedTickDriver.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace Multiplayer
{
struct PerceptionStamp
{
	u64 Time;
	u32 FrameTime;
};

class PerceptionClock
{
	// A new worker can restore the full range of saved 32-bit ages.
	static constexpr u64 WorkerEpoch = u64{1} << 32;

public:
	explicit PerceptionClock(u32 FrameTime) noexcept : PerceptionClock(FrameTime, FrameTime, false) {}

	[[nodiscard]] static PerceptionClock Worker(u32 FrameTime, const AuthoritativeMap* Authority) noexcept
	{
		const u64 Tick = Authority ? Authority->ActivePhasedTick().value_or(Authority->CompletedFixedTick()) : 0;
		return PerceptionClock(WorkerEpoch + Tick * WorkerFixedTickDriver::TickMilliseconds, FrameTime, true);
	}

	[[nodiscard]] PerceptionStamp Now() const noexcept { return Current; }
	[[nodiscard]] std::optional<u64> SimulationTime() const noexcept { return FixedStep ? std::optional{Current.Time} : std::nullopt; }
	// Milliseconds for legacy 32-bit timers: frame time on ordinary levels and tick time on workers. Wraps like the frame time.
	[[nodiscard]] u32 WrappedTime() const noexcept { return static_cast<u32>(Current.Time); }
	[[nodiscard]] float CueDelta(float FrameSeconds) const noexcept
	{
		return FixedStep ? WorkerFixedTickDriver::TickSeconds : FrameSeconds;
	}

	[[nodiscard]] u64 Elapsed(u64 Time) const noexcept
	{
		if (Time == 0 && FixedStep)
		{
			Time = WorkerEpoch;
		}
		return Current.Time - std::min(Current.Time, Time);
	}

	[[nodiscard]] u32 SaveAge(u64 Time) const noexcept
	{
		return static_cast<u32>(std::min<u64>(Elapsed(Time), (std::numeric_limits<u32>::max)()));
	}

	[[nodiscard]] PerceptionStamp RestoreAge(u32 Age) const noexcept
	{
		return {Current.Time - std::min<u64>(Current.Time, Age), Current.FrameTime - std::min(Current.FrameTime, Age)};
	}

private:
	PerceptionClock(u64 Time, u32 FrameTime, bool FixedStep) noexcept : Current{Time, FrameTime}, FixedStep(FixedStep) {}

	PerceptionStamp Current;
	bool FixedStep;
};

inline float DecayHearingThreshold(float Threshold, float Minimum, float SelfFactor, float DecreaseFactor, u32 Quantum, u64 Elapsed)
{
	const float Intervals = static_cast<float>(Elapsed) / static_cast<float>(Quantum);
	return std::max(SelfFactor * Threshold * std::exp(Intervals * std::log(DecreaseFactor)), Minimum);
}
}

