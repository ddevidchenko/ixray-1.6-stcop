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

[[nodiscard]] constexpr bool CanRunWorkerStalkerTick(StalkerRole Role, bool Ready, bool Alive, bool Retiring) noexcept
{
	return Role == StalkerRole::Authority && Ready && Alive && !Retiring;
}

[[nodiscard]] constexpr bool CanServiceWorkerStalkerSound(StalkerRole Role, bool Ready, bool Retiring) noexcept
{
	return Role == StalkerRole::Authority && Ready && !Retiring;
}

template <class Expire, class Register, class Dispatch, class Schedule, class Decide>
[[nodiscard]] bool RunWorkerStalkerDecisions(Expire ExpireDangerLocations, Register RegisterSounds, Dispatch DispatchSounds, Schedule RunScheduler, Decide DecideWeapons)
{
	ExpireDangerLocations();
	RegisterSounds();
	DispatchSounds();
	if (!RunScheduler())
	{
		return false;
	}
	DecideWeapons();
	return true;
}
}

