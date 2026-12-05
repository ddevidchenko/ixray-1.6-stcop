#pragma once

#include "AuthoritativeMap.h"
#include "SolverSteering.h"

#include <bit>
#include <limits>
#include <utility>

namespace Multiplayer
{
struct StalkerSteeringPoint
{
	f32 X = 0.f;
	f32 Y = 0.f;
	f32 Z = 0.f;

	bool operator==(const StalkerSteeringPoint&) const = default;
};

struct StalkerRouteStep
{
	u32 LastReached;
	StalkerSteeringPoint Velocity{};
};

namespace Detail
{
inline bool FiniteSteeringValue(f32 Value) noexcept
{
	static_assert(std::numeric_limits<f32>::is_iec559);
	const volatile u32 Bits = std::bit_cast<u32>(Value);
	return (Bits & 0x7f800000u) != 0x7f800000u;
}

inline bool FiniteSteeringPoint(StalkerSteeringPoint Point) noexcept
{
	return FiniteSteeringValue(Point.X) && FiniteSteeringValue(Point.Y) && FiniteSteeringValue(Point.Z);
}
}

// The route cursor describes reached waypoints. This calculation never
// projects future displacement into the cursor or the physics body.
template <class Waypoint>
[[nodiscard]] StalkerRouteStep FollowStalkerRoute(StalkerSteeringPoint Feet, bool Grounded, u32 LastReached,
	u32 Count, f32 RequestedSpeed, f32 FootRadius, f32 PhysicsStep, Waypoint PointAt) noexcept
{
	if (LastReached >= Count || !Detail::FiniteSteeringPoint(Feet) ||
		!Detail::FiniteSteeringValue(RequestedSpeed) || !Detail::FiniteSteeringValue(FootRadius) ||
		!Detail::FiniteSteeringValue(PhysicsStep) || RequestedSpeed <= 0.f || FootRadius <= 0.f || PhysicsStep <= 0.f)
	{
		return {LastReached};
	}

	while (LastReached + 1 < Count)
	{
		const auto Target = PointAt(LastReached + 1);
		if (!Detail::FiniteSteeringPoint(Target))
		{
			break;
		}
		const f64 Dx = static_cast<f64>(Target.X) - Feet.X;
		const f64 Dz = static_cast<f64>(Target.Z) - Feet.Z;
		const f64 HorizontalSquared = Dx * Dx + Dz * Dz;
		if (Grounded && SolverSteering::ReachedGroundWaypoint(HorizontalSquared, static_cast<f64>(Target.Y) - Feet.Y))
		{
			++LastReached;
			continue;
		}
		if (HorizontalSquared == 0.0)
		{
			break;
		}
		const auto Distance = std::sqrt(HorizontalSquared);
		const auto Speed = SolverSteering::SteeringSpeed(RequestedSpeed,
			static_cast<f32>(std::min(Distance, static_cast<f64>(std::numeric_limits<f32>::max()))), FootRadius, PhysicsStep);
		return {LastReached, {static_cast<f32>(Dx / Distance * Speed), 0.f, static_cast<f32>(Dz / Distance * Speed)}};
	}
	return {LastReached};
}

enum class StalkerSteeringMode { Unavailable, Scripted, PhysicsOnly, Route };

[[nodiscard]] constexpr StalkerSteeringMode SelectStalkerSteeringMode(bool HasBody, bool Interactive,
	bool Scripted, bool PhysicsOnly) noexcept
{
	if (!HasBody)
	{
		return StalkerSteeringMode::Unavailable;
	}
	if (Scripted)
	{
		return StalkerSteeringMode::Scripted;
	}
	if (!Interactive)
	{
		return StalkerSteeringMode::Unavailable;
	}
	return PhysicsOnly ? StalkerSteeringMode::PhysicsOnly : StalkerSteeringMode::Route;
}

struct StalkerSteeringPlan
{
	StalkerSteeringMode Mode;
	bool SyncScriptedPose = false;

	bool operator==(const StalkerSteeringPlan&) const = default;
};

class WorkerStalkerSteering
{
public:
	template <class Work>
	[[nodiscard]] bool Prepare(const AuthoritativeMap& Authority, Work Apply) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Prepare || Phase->Tick <= PreparedTick)
		{
			return false;
		}

		PreparedTick = Phase->Tick;
		Apply(PreparedTick);
		return true;
	}

	void FinishScriptedMotion() noexcept { ScriptedPosePending = true; }

	[[nodiscard]] StalkerSteeringPlan Plan(bool HasBody, bool Interactive, bool Scripted, bool PhysicsOnly) noexcept
	{
		const auto Mode = SelectStalkerSteeringMode(HasBody, Interactive, Scripted, PhysicsOnly);
		if (Mode == StalkerSteeringMode::Scripted)
		{
			ScriptedPosePending = true;
			return {Mode, true};
		}
		return {Mode, Mode != StalkerSteeringMode::Unavailable && std::exchange(ScriptedPosePending, false)};
	}

	[[nodiscard]] bool CanPublishSolved(StalkerSteeringMode Mode) const noexcept
	{
		return !ScriptedPosePending && (Mode == StalkerSteeringMode::Route || Mode == StalkerSteeringMode::PhysicsOnly);
	}

private:
	u64 PreparedTick = 0;
	bool ScriptedPosePending = false;
};
}
