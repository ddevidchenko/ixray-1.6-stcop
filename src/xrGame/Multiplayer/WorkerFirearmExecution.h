#pragma once

#include "ActionDecision.h"
#include "AuthoritativeMap.h"
#include "../../xrNetServer/Multiplayer/CombatantIdentity.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <expected>
#include <limits>

namespace Multiplayer::Coop
{
namespace Detail
{
inline bool IsFiniteFirearmValue(f32 Value) noexcept
{
	// Read integer bits so finite-only floating-point optimization cannot fold this check.
	static_assert(std::numeric_limits<f32>::is_iec559);
	constexpr u32 ExponentMask = 0x7f800000u;
	const volatile u32 Bits = std::bit_cast<u32>(Value);
	return (Bits & ExponentMask) != ExponentMask;
}
}

struct WorkerFirearmBinding
{
	EntityRef Shooter;
	u16 WeaponId = InvalidObjectId;
	u64 WeaponBirth = 0;

	[[nodiscard]] constexpr bool IsBound() const noexcept
	{
		return Shooter.IsAssigned() && WeaponId != InvalidObjectId && WeaponId != Shooter.ObjectId && WeaponBirth != 0;
	}

	bool operator==(const WorkerFirearmBinding&) const = default;
};

struct WorkerFireIntent
{
	// The input or AI owner selects intent for this simulation tick.
	u64 Tick;
	WorkerFirearmBinding Binding;
	bool TriggerHeld = false;
	std::optional<u32> PressId; // An admitted discrete press, if one is due.

	bool operator==(const WorkerFireIntent&) const = default;
};

struct WorkerFirearmPose
{
	u64 Tick;
	WorkerFirearmBinding Binding;
	xr_array<f32, 3> Origin;
	xr_array<f32, 3> Direction;

	bool operator==(const WorkerFirearmPose&) const = default;
};

struct WorkerFirearmStep
{
	FixedStepClock::Duration TickDuration;
	WorkerFireIntent Intent;
	WorkerFirearmPose Pose;
};

class IWorkerFirearmExecutor
{
public:
	virtual ~IWorkerFirearmExecutor() = default;
	// One synchronous Weapons pass, including release and idle. The backend
	// owns cadence, ammunition, and shot creation. The caller commits outcomes with the tick.
	[[nodiscard]] virtual ActionDecision Advance(const WorkerFirearmStep&) noexcept = 0;
};

enum class WorkerFirearmError { WrongPhase, WrongTick, WrongBinding, MissingPose, AlreadyExecuted };

// The map owner keeps one executor per live shooter and firearm binding.
class WorkerFirearmExecution
{
public:
	WorkerFirearmExecution(const AuthoritativeMap& Authority, WorkerFirearmBinding Binding,
		IWorkerFirearmExecutor& Backend) noexcept
		: Authority(Authority), Binding(Binding), Backend(Backend) {}

	WorkerFirearmExecution(const WorkerFirearmExecution&) = delete;
	WorkerFirearmExecution& operator=(const WorkerFirearmExecution&) = delete;

	[[nodiscard]] const WorkerFirearmBinding& GetBinding() const noexcept { return Binding; }

	[[nodiscard]] bool CapturePose(WorkerFirearmPose Sample) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || Sample.Tick != Phase->Tick ||
			!Binding.IsBound() || Sample.Binding != Binding || (Pose && Pose->Tick == Sample.Tick))
		{
			return false;
		}
		if (!std::ranges::all_of(Sample.Origin, Detail::IsFiniteFirearmValue) ||
			!std::ranges::all_of(Sample.Direction, Detail::IsFiniteFirearmValue))
		{
			return false;
		}
		const auto Length = std::hypot(static_cast<double>(Sample.Direction[0]), static_cast<double>(Sample.Direction[1]),
			static_cast<double>(Sample.Direction[2]));
		if (Length == 0.0)
		{
			return false;
		}
		for (auto& Component : Sample.Direction)
		{
			Component = static_cast<f32>(static_cast<double>(Component) / Length);
		}
		Pose = Sample;
		return true;
	}

	[[nodiscard]] std::expected<ActionDecision, WorkerFirearmError> Execute(const WorkerFireIntent& Intent) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Weapons)
		{
			return std::unexpected(WorkerFirearmError::WrongPhase);
		}
		if (Intent.Tick != Phase->Tick)
		{
			return std::unexpected(WorkerFirearmError::WrongTick);
		}
		if (!Binding.IsBound() || Intent.Binding != Binding)
		{
			return std::unexpected(WorkerFirearmError::WrongBinding);
		}
		if (!Pose || Pose->Tick != Phase->Tick)
		{
			return std::unexpected(WorkerFirearmError::MissingPose);
		}
		if (ExecutedAt == Phase->Tick)
		{
			return std::unexpected(WorkerFirearmError::AlreadyExecuted);
		}
		ExecutedAt = Phase->Tick;
		return Backend.Advance({FixedStepClock::Period, Intent, *Pose});
	}

private:
	const AuthoritativeMap& Authority;
	const WorkerFirearmBinding Binding;
	IWorkerFirearmExecutor& Backend;
	std::optional<WorkerFirearmPose> Pose;
	u64 ExecutedAt = 0;
};
}

