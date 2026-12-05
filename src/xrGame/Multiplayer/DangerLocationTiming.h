#pragma once

#include "PerceptionClock.h"

namespace Multiplayer
{
class DangerLocationTiming
{
public:
	explicit DangerLocationTiming(u32 Duration) noexcept : Duration(Duration) {}

	void Start(const PerceptionClock& Clock) noexcept
	{
		Stamp = Clock.Now().Time;
	}

	void Refresh(const PerceptionClock& Clock, const DangerLocationTiming& Incoming) noexcept
	{
		Start(Clock);
		Duration = std::max(Duration, Incoming.Duration);
	}

	[[nodiscard]] bool Retained(const PerceptionClock& Clock, bool SourceIsLive = false) const noexcept
	{
		return SourceIsLive || Clock.Elapsed(Stamp) <= Duration;
	}

	[[nodiscard]] std::optional<float> CoverFactor(const PerceptionClock& Clock) const noexcept
	{
		const u64 Elapsed = Clock.Elapsed(Stamp);
		if (Duration == 0 || Elapsed > Duration)
		{
			return std::nullopt;
		}
		return static_cast<float>(Elapsed) / static_cast<float>(Duration);
	}

private:
	u64 Stamp = 0;
	u32 Duration;
};
}
