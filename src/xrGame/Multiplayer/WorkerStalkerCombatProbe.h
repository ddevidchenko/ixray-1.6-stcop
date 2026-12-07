#pragma once

#include "AuthoritativeMap.h"
#include "WorkerObjectLifetime.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

namespace Multiplayer
{
// The native adapter observes equipment and damage during a tick and validates the live and server death records.
// Only the completed tick can advance the checkpoint or emit its evidence.
class WorkerStalkerCombatProbe
{
public:
	enum class Mark { Armed, Hit, Death, Missing };

	struct WeaponTransition
	{
		WorkerObjectLifetime Life;
		u8 State;
		bool operator==(const WeaponTransition&) const = default;
	};

	struct Body
	{
		enum class DeathState { Alive, Scored, Invalid };

		WorkerObjectLifetime Life;
		DeathState Death = DeathState::Alive;
		std::optional<WeaponTransition> Pending;
	};

	using Pair = xr_array<WorkerObjectLifetime, 2>;
	using Bodies = xr_array<Body, 2>;

	struct Evidence
	{
		xr_array<Mark, 3> Marks{};
		std::size_t Count = 0;
		auto begin() const noexcept { return Marks.begin(); }
		auto end() const noexcept { return begin() + Count; }
	};

	explicit WorkerStalkerCombatProbe(Pair Lives) noexcept : Lives(Lives) {}

	[[nodiscard]] const Pair& Participants() const noexcept { return Lives; }
	[[nodiscard]] bool IsComplete() const noexcept { return Complete; }
	[[nodiscard]] bool WaitingForWeapons() const noexcept { return !Armed && !Complete; }

	void ObserveArmed(const AuthoritativeMap& Authority) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (WaitingForWeapons() && Phase && Phase->Phase == TickPhase::Weapons)
		{
			ArmedTick = Phase->Tick;
		}
	}

	void ObserveHit(const AuthoritativeMap& Authority, WorkerObjectLifetime Attacker, WorkerObjectLifetime Victim) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (Complete || !Phase || Phase->Phase != TickPhase::ResolveAndCommit || (!Armed && ArmedTick != Phase->Tick))
		{
			return;
		}
		for (std::size_t Side = 0; Side < Lives.size(); ++Side)
		{
			if (Lives[Side] == Victim && Lives[1 - Side] == Attacker)
			{
				Stalkers[Side].HitTick = Phase->Tick;
			}
		}
	}

	[[nodiscard]] std::optional<Evidence> Publish(const AuthoritativeMap& Authority, u64 Tick, const Bodies& Observations) noexcept
	{
		if (!Authority.IsFixedStepReady() || Authority.ActiveTickPhase() || Authority.CompletedFixedTick() != Tick)
		{
			return std::nullopt;
		}
		Evidence Result;
		if (Complete || Tick <= PublishedTick)
		{
			return Result;
		}
		bool ScoredDeath = false;
		for (std::size_t Side = 0; Side < Lives.size(); ++Side)
		{
			const auto& Observed = Observations[Side];
			if (Observed.Life != Lives[Side])
			{
				return std::nullopt;
			}
			if (Observed.Death != Body::DeathState::Alive)
			{
				const auto& Stalker = Stalkers[Side];
				if (Observed.Death != Body::DeathState::Scored || (!Stalker.Hit && Stalker.HitTick != Tick))
				{
					return std::nullopt;
				}
				ScoredDeath = true;
			}
		}
		PublishedTick = Tick;
		if (!Armed && ArmedTick == Tick)
		{
			Armed = true;
			Result.Marks[Result.Count++] = Mark::Armed;
		}
		const bool HadHit = Stalkers[0].Hit || Stalkers[1].Hit;
		for (auto& Stalker : Stalkers)
		{
			Stalker.Hit |= Stalker.HitTick == Tick;
		}
		const bool HasHit = Stalkers[0].Hit || Stalkers[1].Hit;
		if (!HadHit && HasHit)
		{
			Result.Marks[Result.Count++] = Mark::Hit;
		}
		if (ScoredDeath)
		{
			Result.Marks[Result.Count++] = Mark::Death;
			Complete = true;
		}
		else if (Armed && !HasHit && WeaponStalled(Tick, Observations))
		{
			Result.Marks[Result.Count++] = Mark::Missing;
			Complete = true;
		}
		return Result;
	}

private:
	bool WeaponStalled(u64 Tick, const Bodies& Observations) noexcept
	{
		constexpr u64 Timeout = std::chrono::seconds{2} / FixedStepClock::Period;
		for (std::size_t Side = 0; Side < Lives.size(); ++Side)
		{
			auto& Stalker = Stalkers[Side];
			const auto& Pending = Observations[Side].Pending;
			if (Stalker.Pending != Pending)
			{
				Stalker.Pending = Pending;
				Stalker.PendingSince = Tick;
			}
			if (Pending && Tick - Stalker.PendingSince >= Timeout)
			{
				return true;
			}
		}
		return false;
	}

	struct StalkerObservation
	{
		u64 HitTick = 0;
		bool Hit = false;
		std::optional<WeaponTransition> Pending;
		u64 PendingSince = 0;
	};

	Pair Lives;
	xr_array<StalkerObservation, 2> Stalkers{};
	u64 ArmedTick = 0;
	u64 PublishedTick = 0;
	bool Armed = false;
	bool Complete = false;
};
}
