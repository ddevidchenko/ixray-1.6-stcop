#pragma once

#include "AuthoritativeMap.h"
#include "SolverSteering.h"

#include <bit>
#include <limits>
#include <utility>

namespace Multiplayer
{
struct CreatureSteeringPoint
{
	f32 X = 0.f;
	f32 Y = 0.f;
	f32 Z = 0.f;

	bool operator==(const CreatureSteeringPoint&) const = default;
};

struct CreatureRouteStep
{
	u32 LastReached;
	CreatureSteeringPoint Velocity{};
};

namespace Detail
{
inline bool FiniteSteeringValue(f32 Value) noexcept
{
	static_assert(std::numeric_limits<f32>::is_iec559);
	const volatile u32 Bits = std::bit_cast<u32>(Value);
	return (Bits & 0x7f800000u) != 0x7f800000u;
}

inline bool FiniteSteeringPoint(CreatureSteeringPoint Point) noexcept
{
	return FiniteSteeringValue(Point.X) && FiniteSteeringValue(Point.Y) && FiniteSteeringValue(Point.Z);
}
}

// The route cursor describes reached waypoints. This calculation never
// projects future displacement into the cursor or the physics body.
template <class Waypoint>
[[nodiscard]] CreatureRouteStep FollowCreatureRoute(CreatureSteeringPoint Feet, bool Grounded, u32 LastReached,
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

// Flight moves a creature without a body, such as a hidden poltergeist, along its route without physics.
enum class CreatureSteeringMode { Unavailable, Scripted, PhysicsOnly, Route, Flight };

[[nodiscard]] constexpr CreatureSteeringMode SelectCreatureSteeringMode(bool HasBody, bool Interactive,
	bool Scripted, bool PhysicsOnly, bool FliesWithoutBody) noexcept
{
	if (!HasBody)
	{
		return FliesWithoutBody ? CreatureSteeringMode::Flight : CreatureSteeringMode::Unavailable;
	}
	if (Scripted)
	{
		return CreatureSteeringMode::Scripted;
	}
	if (!Interactive)
	{
		return CreatureSteeringMode::Unavailable;
	}
	return PhysicsOnly ? CreatureSteeringMode::PhysicsOnly : CreatureSteeringMode::Route;
}

struct CreatureSteeringPlan
{
	CreatureSteeringMode Mode;
	bool SyncScriptedPose = false;
	// Physics alone moves the body, as during a monster jump, so it gets no AI control: on frames the movement update
	// drives such a body with zero speed, which clears the control left from running.
	bool ReleaseControl = false;

	bool operator==(const CreatureSteeringPlan&) const = default;
};

class WorkerCreatureSteering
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

	[[nodiscard]] CreatureSteeringPlan Plan(bool HasBody, bool Interactive, bool Scripted, bool PhysicsOnly,
		bool FliesWithoutBody) noexcept
	{
		const auto Mode = SelectCreatureSteeringMode(HasBody, Interactive, Scripted, PhysicsOnly, FliesWithoutBody);
		if (Mode == CreatureSteeringMode::Scripted)
		{
			ScriptedPosePending = true;
			return {Mode, true};
		}
		// A pending handoff waits for a body; flight has none to synchronize.
		const bool HandsOff = Mode != CreatureSteeringMode::Unavailable && Mode != CreatureSteeringMode::Flight;
		return {Mode, HandsOff && std::exchange(ScriptedPosePending, false),
			Mode == CreatureSteeringMode::PhysicsOnly};
	}

	[[nodiscard]] bool CanPublishSolved(CreatureSteeringMode Mode) const noexcept
	{
		return Mode == CreatureSteeringMode::Flight ||
			   (!ScriptedPosePending && (Mode == CreatureSteeringMode::Route || Mode == CreatureSteeringMode::PhysicsOnly));
	}

private:
	u64 PreparedTick = 0;
	bool ScriptedPosePending = false;
};
}
