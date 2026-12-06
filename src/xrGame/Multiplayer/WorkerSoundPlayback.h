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

// Plays the sounds of worker-owned stalkers and mutants once per fixed tick, in ID order. It runs in PoseHistory after
// every pose and animation event of the tick, so cues queued by those events start on the same tick.
class WorkerCreatureSoundPass
{
public:
	template <class Roster, class Collect, class Update>
	[[nodiscard]] bool Run(const AuthoritativeMap& Authority, u64 Tick, Roster& Lives, Collect CollectLives, Update UpdateLife)
	{
		if (Authority.ActiveTickPhase() != TickPhaseContext{TickPhase::PoseHistory, Tick} || Tick <= UpdatedTick)
		{
			return false;
		}

		UpdatedTick = Tick;
		Lives.clear();
		CollectLives(Lives);
		std::ranges::sort(Lives, {}, [](const auto& Life) { return Life.Id; });
		for (const auto& Life : Lives)
		{
			UpdateLife(Life);
		}
		return true;
	}

private:
	u64 UpdatedTick = 0;
};
}

