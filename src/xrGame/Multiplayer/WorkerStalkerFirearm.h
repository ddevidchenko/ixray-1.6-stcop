#pragma once

#include "StalkerAuthority.h"
#include "WorkerFirearmExecution.h"

namespace Multiplayer::Coop
{
[[nodiscard]] constexpr bool UsesWorkerStalkerFirearm(bool Standalone, StalkerRole ShooterRole,
	bool LocalServerWeapon, bool SupportedFirearm) noexcept
{
	return Standalone && ShooterRole == StalkerRole::Authority && LocalServerWeapon && SupportedFirearm;
}

// A weapon that a worker-owned monster holds by telekinesis fires on the fixed tick until a body picks it up.
[[nodiscard]] constexpr bool UsesWorkerLiftedFirearm(bool Standalone, bool LiftedByWorkerMonster, bool Parented, bool LocalServerWeapon, bool SupportedCartridge) noexcept
{
	return Standalone && LiftedByWorkerMonster && !Parented && LocalServerWeapon && SupportedCartridge;
}

[[nodiscard]] inline bool WorkerStalkerRechargeReady(const AuthoritativeMap& Authority, std::optional<u64> LastShot,
	FixedStepClock::Duration Recharge) noexcept
{
	if (!LastShot || Recharge <= FixedStepClock::Duration::zero())
	{
		return true;
	}
	const u64 Tick = Authority.ActivePhasedTick().value_or(Authority.CompletedFixedTick());
	constexpr auto Period = FixedStepClock::Period;
	const auto Delay = Recharge / Period + (Recharge % Period != FixedStepClock::Duration::zero());
	return Tick >= *LastShot && Tick - *LastShot >= static_cast<u64>(Delay);
}

// Kept on the native weapon. The shooter is the stalker that equips the weapon or the monster that lifts it. The caller
// re-resolves the shooter life and weapon birth in Weapons before supplying Current.
class WorkerStalkerFirearm
{
public:
	[[nodiscard]] bool CapturePose(const AuthoritativeMap& Authority, WorkerFirearmPose Pose,
		IWorkerFirearmExecutor& Backend) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || Phase->Tick != Pose.Tick || !Pose.Binding.IsBound())
		{
			return false;
		}
		if (Map != &Authority || !Execution || Execution->GetBinding() != Pose.Binding)
		{
			Execution.emplace(Authority, Pose.Binding, Backend);
			Map = &Authority;
		}
		return Execution->CapturePose(Pose);
	}

	[[nodiscard]] std::expected<ActionDecision, WorkerFirearmError> RunWeapons(
		const AuthoritativeMap& Authority, WorkerFirearmBinding Current, bool Working) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Weapons)
		{
			return std::unexpected(WorkerFirearmError::WrongPhase);
		}
		if (Map != &Authority || !Execution)
		{
			return std::unexpected(WorkerFirearmError::MissingPose);
		}
		return Execution->Execute({Phase->Tick, Current, Working, {}});
	}

	void Reset() noexcept
	{
		Execution.reset();
		Map = nullptr;
	}

private:
	const AuthoritativeMap* Map = nullptr;
	std::optional<WorkerFirearmExecution> Execution;
};

}
