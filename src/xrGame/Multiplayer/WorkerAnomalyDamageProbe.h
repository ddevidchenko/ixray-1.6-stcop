#pragma once

#include "AuthoritativeMap.h"
#include "WorkerObjectLifetime.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

namespace Multiplayer
{
class WorkerAnomalyDamageProbe
{
public:
	static constexpr u64 DeadlineTicks = std::chrono::seconds{24} / FixedStepClock::Period;
	enum class Mark { Advanced, Blowout, Damage, Missing, WrongStep };

	struct Evidence
	{
		xr_array<Mark, 3> Marks{};
		std::size_t Count = 0;
		auto begin() const noexcept { return Marks.begin(); }
		auto end() const noexcept { return begin() + Count; }
	};

	WorkerAnomalyDamageProbe(WorkerObjectLifetime Zone, WorkerObjectLifetime Target) noexcept : Zone(Zone), Target(Target) {}

	[[nodiscard]] WorkerObjectLifetime ZoneLife() const noexcept { return Zone; }
	[[nodiscard]] WorkerObjectLifetime TargetLife() const noexcept { return Target; }
	[[nodiscard]] bool IsComplete() const noexcept { return Complete; }

	void ObserveStep(const AuthoritativeMap& Authority, WorkerObjectLifetime Life, u32 Elapsed, bool Blowout) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Complete && Life == Zone && Phase && Phase->Phase == TickPhase::ResolveAndCommit)
		{
			ValidStep = StepTick != Phase->Tick && std::chrono::milliseconds{Elapsed} == FixedStepClock::Period;
			StepTick = Phase->Tick;
			BlowingOut = Blowout;
		}
	}

	// The native caller observes heat damage after the live and server health records agree.
	void ObserveDamage(const AuthoritativeMap& Authority, WorkerObjectLifetime Source, WorkerObjectLifetime Victim,
		WorkerObjectLifetime Weapon) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Complete && Source == Zone && Victim == Target && Weapon == Zone && Phase &&
			Phase->Phase == TickPhase::ResolveAndCommit && Phase->Tick == StepTick && ValidStep && BlowingOut)
		{
			DamageTick = Phase->Tick;
		}
	}

	[[nodiscard]] Evidence Publish(const AuthoritativeMap& Authority, u64 Tick) noexcept
	{
		Evidence Result;
		if (Complete || Tick <= PublishedTick || !Authority.IsFixedStepReady() || Authority.ActiveTickPhase() ||
			Authority.CompletedFixedTick() != Tick)
		{
			return Result;
		}
		PublishedTick = Tick;
		if (StartedTick == 0 && StepTick != Tick)
		{
			return Result;
		}
		if (StepTick != Tick || !ValidStep)
		{
			Complete = true;
			Result.Marks[Result.Count++] = Mark::WrongStep;
			return Result;
		}
		if (StartedTick == 0)
		{
			StartedTick = Tick;
			Result.Marks[Result.Count++] = Mark::Advanced;
		}
		if (!PublishedBlowout && BlowingOut)
		{
			Result.Marks[Result.Count++] = Mark::Blowout;
			PublishedBlowout = true;
		}
		if (DamageTick == Tick)
		{
			Result.Marks[Result.Count++] = Mark::Damage;
			Complete = true;
		}
		else if (Tick - StartedTick >= DeadlineTicks)
		{
			Complete = true;
			return {{Mark::Missing}, 1};
		}
		return Result;
	}

private:
	WorkerObjectLifetime Zone;
	WorkerObjectLifetime Target;
	u64 StepTick = 0;
	u64 StartedTick = 0;
	u64 PublishedTick = 0;
	u64 DamageTick = 0;
	bool ValidStep = false;
	bool BlowingOut = false;
	bool PublishedBlowout = false;
	bool Complete = false;
};
}
