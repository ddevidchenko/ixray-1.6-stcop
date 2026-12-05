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

enum class WorkerEmissionPhase : u8
{
	Idle,
	Warning,
	Impact,
	Recovery,
};

struct WorkerEmissionPhaseDurations
{
	u64 WarningTicks;
	u64 ImpactTicks;
	u64 RecoveryTicks;
};

[[nodiscard]] constexpr const char* WorkerEmissionPhaseName(WorkerEmissionPhase Phase) noexcept
{
	switch (Phase)
	{
		case WorkerEmissionPhase::Warning:
			return "warning";
		case WorkerEmissionPhase::Impact:
			return "impact";
		case WorkerEmissionPhase::Recovery:
			return "recovery";
		default:
			return "idle";
	}
}

class WorkerEmissionScheduler
{
public:
	[[nodiscard]] static std::optional<WorkerEmissionScheduler> Start(
		u64 GameTime, WorkerEmissionInterval Initial, WorkerEmissionInterval Repeat, WorkerEmissionPhaseDurations Durations, u32 Seed
	)
	{
		if (!Initial.Minimum || Initial.Minimum > Initial.Maximum || !Repeat.Minimum || Repeat.Minimum > Repeat.Maximum ||
			!Durations.WarningTicks || !Durations.ImpactTicks || !Durations.RecoveryTicks)
		{
			return std::nullopt;
		}
		return WorkerEmissionScheduler(GameTime, Initial, Repeat, Durations, Seed);
	}

	[[nodiscard]] WorkerEmissionPhase Phase() const noexcept
	{
		if (!Active)
		{
			return WorkerEmissionPhase::Idle;
		}
		u64 Elapsed = LastTick - Active->StartTick;
		if (Elapsed < Durations.WarningTicks)
		{
			return WorkerEmissionPhase::Warning;
		}
		Elapsed -= Durations.WarningTicks;
		if (Elapsed < Durations.ImpactTicks)
		{
			return WorkerEmissionPhase::Impact;
		}
		return Elapsed - Durations.ImpactTicks < Durations.RecoveryTicks ? WorkerEmissionPhase::Recovery : WorkerEmissionPhase::Idle;
	}

	[[nodiscard]] bool TakeImpact(u64 Tick) noexcept
	{
		if (!Active || Active->ImpactTaken || LastTick != Tick || Tick - Active->StartTick != Durations.WarningTicks)
		{
			return false;
		}
		Active->ImpactTaken = true;
		return true;
	}

	template <class StartEffect>
	std::optional<u64> Advance(u64 Tick, u64 GameTime, u64 PlayingEffect, StartEffect TryStart)
	{
		if (Tick <= LastTick)
		{
			return std::nullopt;
		}
		const bool PhaseWasActive = Phase() != WorkerEmissionPhase::Idle;
		LastTick = Tick;
		const u64 ElapsedGameTime = GameTime >= LastGameTime ? GameTime - LastGameTime : 0;
		LastGameTime = GameTime;

		if (Active)
		{
			// Rearm once the fixed phases and this emission's own weather playback have ended.
			const bool Ended = Phase() == WorkerEmissionPhase::Idle;
			const auto Recovery = Ended && PhaseWasActive ? std::optional(Active->StartTick) : std::nullopt;
			if (Ended && PlayingEffect != Active->Effect)
			{
				Active.reset();
				Remaining = Delay(Repeat);
			}
			return Recovery;
		}

		Remaining -= std::min(Remaining, ElapsedGameTime);
		if (Remaining == 0 && PlayingEffect == 0)
		{
			if (const u64 Effect = TryStart())
			{
				Active = Emission{Tick, Effect};
			}
		}
		return std::nullopt;
	}

private:
	struct Emission
	{
		u64 StartTick;
		u64 Effect;
		bool ImpactTaken = false;
	};

	WorkerEmissionScheduler(u64 GameTime, WorkerEmissionInterval Initial, WorkerEmissionInterval Repeat, WorkerEmissionPhaseDurations Durations, u32 Seed) : Repeat(Repeat), Durations(Durations), Random(Seed), LastGameTime(GameTime), Remaining(Delay(Initial))
	{
	}

	u64 Delay(WorkerEmissionInterval Interval)
	{
		return u64{std::uniform_int_distribution<u32>(Interval.Minimum, Interval.Maximum)(Random)} * 1000;
	}

	WorkerEmissionInterval Repeat;
	WorkerEmissionPhaseDurations Durations;
	std::minstd_rand Random;
	u64 LastGameTime;
	u64 Remaining;
	u64 LastTick = 0;
	std::optional<Emission> Active;
};

[[nodiscard]] inline bool WorkerEmissionIsDay(u64 GameTime)
{
	constexpr u64 HourMilliseconds = 3600000;
	const u64 Hour = (GameTime / HourMilliseconds) % 24;
	return Hour >= 5 && Hour <= 20;
}
} // namespace Multiplayer
