#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <optional>
#include <random>

namespace Multiplayer
{
struct WorkerEmissionInterval
{
	u32 Minimum;
	u32 Maximum;
};

class WorkerEmissionScheduler
{
public:
	[[nodiscard]] static std::optional<WorkerEmissionScheduler> Start(
		u64 GameTime, WorkerEmissionInterval Initial, WorkerEmissionInterval Repeat, u32 Seed
	)
	{
		if (!Initial.Minimum || Initial.Minimum > Initial.Maximum || !Repeat.Minimum || Repeat.Minimum > Repeat.Maximum)
		{
			return std::nullopt;
		}
		return WorkerEmissionScheduler(GameTime, Initial, Repeat, Seed);
	}

	template <class StartEffect>
	void Advance(u64 GameTime, u64 PlayingEffect, StartEffect TryStart)
	{
		const u64 Elapsed = GameTime >= LastGameTime ? GameTime - LastGameTime : 0;
		LastGameTime = GameTime;
		if (ActiveEffect)
		{
			if (PlayingEffect != ActiveEffect)
			{
				ActiveEffect = 0;
				Remaining = Delay(Repeat);
			}
			return;
		}

		Remaining -= std::min(Remaining, Elapsed);
		if (Remaining == 0 && PlayingEffect == 0)
		{
			ActiveEffect = TryStart();
		}
	}

private:
	WorkerEmissionScheduler(u64 GameTime, WorkerEmissionInterval Initial, WorkerEmissionInterval Repeat, u32 Seed) : Repeat(Repeat), Random(Seed), LastGameTime(GameTime), Remaining(Delay(Initial))
	{
	}

	u64 Delay(WorkerEmissionInterval Interval)
	{
		return u64{std::uniform_int_distribution<u32>(Interval.Minimum, Interval.Maximum)(Random)} * 1000;
	}

	WorkerEmissionInterval Repeat;
	std::minstd_rand Random;
	u64 LastGameTime;
	u64 Remaining;
	u64 ActiveEffect = 0;
};

[[nodiscard]] inline bool WorkerEmissionIsDay(u64 GameTime)
{
	constexpr u64 HourMilliseconds = 3600000;
	const u64 Hour = (GameTime / HourMilliseconds) % 24;
	return Hour >= 5 && Hour <= 20;
}
} // namespace Multiplayer
