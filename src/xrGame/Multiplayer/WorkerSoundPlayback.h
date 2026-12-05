#pragma once

#include "WorkerFixedTickDriver.h"

#include <algorithm>

namespace Multiplayer
{
class WorkerSoundClock
{
public:
	[[nodiscard]] u64 Now(const AuthoritativeMap* Authority) const noexcept
	{
		const u64 Tick = Authority ? Authority->ActivePhasedTick().value_or(Authority->CompletedFixedTick()) : 0;
		return std::max(Tick, LastPoseTick) * WorkerFixedTickDriver::TickMilliseconds;
	}

	[[nodiscard]] std::optional<u64> AdvancePose(const AuthoritativeMap& Authority, u64 Tick) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || Phase->Tick != Tick || Tick <= LastPoseTick)
		{
			return {};
		}

		LastPoseTick = Tick;
		return Tick * WorkerFixedTickDriver::TickMilliseconds;
	}

private:
	u64 LastPoseTick = 0;
};

struct SoundPlaybackTiming
{
	u64 EarliestStart = 0;
	u64 RetireAt = 0;
	bool Started = false;

	[[nodiscard]] bool Due(u64 Now) const noexcept { return !Started && EarliestStart <= Now; }
	[[nodiscard]] bool WorkerExpired(u64 Now) const noexcept { return Started && RetireAt <= Now; }
	[[nodiscard]] bool StartOnWorker(u64 Now) noexcept
	{
		if (!Due(Now))
		{
			return false;
		}

		// Starting at a tick boundary preserves the full clip duration and stop delay.
		RetireAt += Now - EarliestStart;
		Started = true;
		return true;
	}
};
}

