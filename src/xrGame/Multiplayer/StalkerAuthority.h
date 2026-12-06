#pragma once

namespace Multiplayer
{
enum class StalkerRole
{
	Inactive,
	Authority,
	Replica,
};

[[nodiscard]] constexpr StalkerRole ResolveStalkerRole(bool Server, bool Local) noexcept
{
	if (Server != Local)
	{
		return StalkerRole::Inactive;
	}
	return Server ? StalkerRole::Authority : StalkerRole::Replica;
}

enum class StalkerWeaponPlannerPass { Frame, Scheduler, FixedTick };

[[nodiscard]] constexpr StalkerWeaponPlannerPass ResolveStalkerWeaponPlannerPass(bool StandaloneWorker, bool HasAction) noexcept
{
	if (StandaloneWorker)
	{
		return StalkerWeaponPlannerPass::FixedTick;
	}
	return HasAction ? StalkerWeaponPlannerPass::Frame : StalkerWeaponPlannerPass::Scheduler;
}

enum class WorkerCreatureKind { Other, Stalker, Monster };

// A map worker owns the movement of its authoritative stalkers and mutants. Rats keep their frame drivers.
[[nodiscard]] constexpr bool OwnsWorkerCreature(bool StandaloneWorker, WorkerCreatureKind Kind, StalkerRole Role) noexcept
{
	return StandaloneWorker && Kind != WorkerCreatureKind::Other && Role == StalkerRole::Authority;
}

[[nodiscard]] constexpr bool CanRunWorkerCreatureTick(StalkerRole Role, bool Ready, bool Alive, bool Retiring) noexcept
{
	return Role == StalkerRole::Authority && Ready && Alive && !Retiring;
}

// Worker sounds keep playing on corpses until the life retires.
[[nodiscard]] constexpr bool CanServiceWorkerCreatureSound(StalkerRole Role, bool Ready, bool Retiring) noexcept
{
	return Role == StalkerRole::Authority && Ready && !Retiring;
}

template <class Expire, class Register, class Dispatch, class Schedule, class Distribute, class Plan>
[[nodiscard]] bool RunWorkerStalkerDecisions(Expire ExpireDangerLocations, Register RegisterSounds, Dispatch DispatchSounds, Schedule RunScheduler, Distribute DistributeEnemies, Plan PlanStalkers)
{
	ExpireDangerLocations();
	RegisterSounds();
	DispatchSounds();
	if (!RunScheduler())
	{
		return false;
	}
	DistributeEnemies();
	PlanStalkers();
	return true;
}
}

