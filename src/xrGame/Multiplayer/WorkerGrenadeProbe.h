#pragma once

#include "AuthoritativeMap.h"
#include "WorkerObjectLifetime.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

namespace Multiplayer
{
class WorkerGrenadeProbe
{
public:
	static constexpr u32 FuseMilliseconds = 1000;
	static constexpr u64 FuseTicks = std::chrono::milliseconds{FuseMilliseconds} / FixedStepClock::Period;
	static constexpr u64 BlastDeadlineTicks = std::chrono::seconds{3} / FixedStepClock::Period;

	enum class Mark { Armed, Exploded, Damage, Missing, WrongTick };

	struct Evidence
	{
		xr_array<Mark, 2> Marks{};
		std::size_t Count = 0;
		auto begin() const noexcept { return Marks.begin(); }
		auto end() const noexcept { return begin() + Count; }
	};

	WorkerGrenadeProbe(WorkerObjectLifetime Grenade, WorkerObjectLifetime Initiator, WorkerObjectLifetime Target) noexcept
		: Grenade(Grenade), Initiator(Initiator), Target(Target) {}

	[[nodiscard]] WorkerObjectLifetime GrenadeLife() const noexcept { return Grenade; }
	[[nodiscard]] WorkerObjectLifetime TargetLife() const noexcept { return Target; }
	[[nodiscard]] bool NeedsArming() const noexcept { return ArmedTick == 0; }
	[[nodiscard]] bool IsComplete() const noexcept { return Complete; }

	void ObserveArmed(const AuthoritativeMap& Authority, WorkerObjectLifetime Life) noexcept
	{
		const u64 Tick = ResolvingTick(Authority);
		if (!Complete && NeedsArming() && Life == Grenade)
		{
			ArmedTick = Tick;
		}
	}

	void ObserveDetonation(const AuthoritativeMap& Authority, WorkerObjectLifetime Life) noexcept
	{
		const u64 Tick = ResolvingTick(Authority);
		if (!Complete && !NeedsArming() && DetonationTick == 0 && Life == Grenade)
		{
			DetonationTick = Tick;
		}
	}

	// The native caller observes only explosion damage reflected in both the live object and server record.
	void ObserveBlast(const AuthoritativeMap& Authority, WorkerObjectLifetime Source, WorkerObjectLifetime Victim,
		WorkerObjectLifetime Weapon) noexcept
	{
		const u64 Tick = ResolvingTick(Authority);
		if (!Complete && Tick != 0 && DetonationTick != 0 && Source == Initiator && Victim == Target && Weapon == Grenade)
		{
			DamageTick = Tick;
		}
	}

	[[nodiscard]] Evidence Publish(const AuthoritativeMap& Authority, u64 Tick) noexcept
	{
		Evidence Result;
		if (Complete || Tick <= PublishedTick || !Authority.IsFixedStepReady() || Authority.ActiveTickPhase() ||
			Authority.CompletedFixedTick() != Tick || NeedsArming())
		{
			return Result;
		}
		PublishedTick = Tick;
		const u64 Age = Tick - ArmedTick;
		if (DetonationTick == Tick && Age != FuseTicks)
		{
			Complete = true;
			Result.Marks[Result.Count++] = Mark::WrongTick;
			return Result;
		}
		if (Tick == ArmedTick)
		{
			Result.Marks[Result.Count++] = Mark::Armed;
		}
		if (DetonationTick == Tick)
		{
			Result.Marks[Result.Count++] = Mark::Exploded;
		}
		if (DamageTick == Tick)
		{
			Complete = true;
			Result.Marks[Result.Count++] = Mark::Damage;
		}
		else if ((DetonationTick == 0 && Age >= FuseTicks) ||
			(DetonationTick != 0 && Tick - DetonationTick >= BlastDeadlineTicks))
		{
			Complete = true;
			Result.Marks[Result.Count++] = Mark::Missing;
		}
		return Result;
	}

private:
	static u64 ResolvingTick(const AuthoritativeMap& Authority) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		return Phase && Phase->Phase == TickPhase::ResolveAndCommit ? Phase->Tick : 0;
	}

	WorkerObjectLifetime Grenade;
	WorkerObjectLifetime Initiator;
	WorkerObjectLifetime Target;
	u64 ArmedTick = 0;
	u64 DetonationTick = 0;
	u64 DamageTick = 0;
	u64 PublishedTick = 0;
	bool Complete = false;
};
}
