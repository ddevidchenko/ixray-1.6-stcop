#pragma once

#include "AuthoritativeMap.h"
#include "WorkerObjectLifetime.h"

#include <cmath>

namespace Multiplayer
{
class WorkerMutantMeleeProbe
{
public:
	static constexpr u64 DeadlineTicks = std::chrono::seconds{24} / FixedStepClock::Period;

	struct Position
	{
		float X;
		float Z;
	};

	struct Evidence
	{
		u64 Tick;
		bool Seeded = false;
		bool Steered = false;
		bool Melee = false;
		bool Missing = false;
		bool operator==(const Evidence&) const = default;
	};

	WorkerMutantMeleeProbe(WorkerObjectLifetime Mutant, WorkerObjectLifetime Target) noexcept : Mutant(Mutant), Target(Target) {}

	[[nodiscard]] WorkerObjectLifetime MutantLife() const noexcept { return Mutant; }
	[[nodiscard]] WorkerObjectLifetime TargetLife() const noexcept { return Target; }
	[[nodiscard]] bool IsComplete() const noexcept { return Complete; }

	void ObserveRoute(const AuthoritativeMap& Authority, WorkerObjectLifetime Life) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Complete && Life == Mutant && Phase && Phase->Phase == TickPhase::Prepare)
		{
			RouteTick = Phase->Tick;
		}
	}

	void ObservePose(const AuthoritativeMap& Authority, WorkerObjectLifetime Life, Position Solved) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Complete && Life == Mutant && Phase && Phase->Phase == TickPhase::PoseHistory &&
			std::isfinite(Solved.X) && std::isfinite(Solved.Z))
		{
			Pose = Solved;
			PoseTick = Phase->Tick;
		}
	}

	// The native adapter calls this after a wound changes the target's health and updates the server record.
	void ObserveWound(const AuthoritativeMap& Authority, WorkerObjectLifetime Attacker, WorkerObjectLifetime Victim,
		WorkerObjectLifetime Weapon) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Complete && Attacker == Mutant && Victim == Target && Weapon == Mutant &&
			Phase && Phase->Phase == TickPhase::ResolveAndCommit)
		{
			WoundTick = Phase->Tick;
		}
	}

	[[nodiscard]] std::optional<Evidence> Publish(const AuthoritativeMap& Authority, u64 Tick) noexcept
	{
		if (Complete || Tick <= PublishedTick || !Authority.IsFixedStepReady() || Authority.ActiveTickPhase() ||
			Authority.CompletedFixedTick() != Tick)
		{
			return std::nullopt;
		}
		PublishedTick = Tick;
		if (SeedTick == 0)
		{
			if (PoseTick == Tick)
			{
				LastPose = Pose;
				LastPoseTick = Tick;
				SeedTick = Tick;
				return Evidence{.Tick = Tick, .Seeded = true};
			}
			return std::nullopt;
		}

		Evidence Result{.Tick = Tick};
		if (PoseTick == Tick)
		{
			if (!HasSteered && RouteTick == Tick && LastPoseTick == Tick - 1)
			{
				RoutedDisplacement.X += Pose.X - LastPose.X;
				RoutedDisplacement.Z += Pose.Z - LastPose.Z;
				const auto [X, Z] = RoutedDisplacement;
				Result.Steered = X * X + Z * Z >= .5f * .5f;
				HasSteered = Result.Steered;
			}
			LastPose = Pose;
			LastPoseTick = Tick;
		}
		Result.Melee = HasSteered && PoseTick == Tick && WoundTick == Tick;
		if (!Result.Melee && Tick - SeedTick >= DeadlineTicks)
		{
			Complete = true;
			return Evidence{.Tick = Tick, .Missing = true};
		}
		Complete = Result.Melee;
		return Result.Steered || Complete ? std::optional(Result) : std::nullopt;
	}

private:
	WorkerObjectLifetime Mutant;
	WorkerObjectLifetime Target;
	Position Pose{};
	Position LastPose{};
	Position RoutedDisplacement{};
	u64 SeedTick = 0;
	u64 RouteTick = 0;
	u64 PoseTick = 0;
	u64 LastPoseTick = 0;
	u64 WoundTick = 0;
	u64 PublishedTick = 0;
	bool HasSteered = false;
	bool Complete = false;
};
}
