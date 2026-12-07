#pragma once

#include "WorkerCreatureSteering.h"

#include <cmath>

namespace Multiplayer
{
// Where a hidden poltergeist's glide leaves it: its route position, the waypoint its segment starts at, and the speed
// its animation reads.
struct PoltergeistGlide
{
	CreatureSteeringPoint Position{};
	u32 Cursor = 0;
	f32 Speed = 0.f;
	bool operator==(const PoltergeistGlide&) const = default;
};

namespace Detail
{
inline f32 SteeringDistance(CreatureSteeringPoint From, CreatureSteeringPoint To) noexcept
{
	const f64 Dx = static_cast<f64>(To.X) - From.X;
	const f64 Dy = static_cast<f64>(To.Y) - From.Y;
	const f64 Dz = static_cast<f64>(To.Z) - From.Z;
	return static_cast<f32>(std::sqrt(Dx * Dx + Dy * Dy + Dz * Dz));
}
}

// Glides a poltergeist without a body along its route for Seconds at DesiredSpeed. The glide first skips waypoints the
// poltergeist has already passed, then travels the distance through as many waypoints as it reaches and stops on the
// last one at zero speed. A glide that cannot move holds with zero speed.
template <class Waypoint>
[[nodiscard]] PoltergeistGlide GlideAlongRoute(CreatureSteeringPoint Position, u32 Cursor, u32 Count, f32 DesiredSpeed,
	f32 Seconds, Waypoint PointAt) noexcept
{
	const PoltergeistGlide Hold{Position, Cursor, 0.f};
	if (Cursor + 1 >= Count || !Detail::FiniteSteeringPoint(Position) || !Detail::FiniteSteeringValue(DesiredSpeed) ||
		!Detail::FiniteSteeringValue(Seconds) || DesiredSpeed <= 0.f || Seconds <= 0.f)
	{
		return Hold;
	}

	// A position beyond the cursor's waypoint, and nearer the next one than the segment is long, has passed it.
	while (Cursor + 2 < Count)
	{
		const auto Start = PointAt(Cursor);
		const auto End = PointAt(Cursor + 1);
		if (!Detail::FiniteSteeringPoint(Start) || !Detail::FiniteSteeringPoint(End))
		{
			return {Position, Cursor, 0.f};
		}
		const f32 FromStart = Detail::SteeringDistance(Position, Start);
		if (FromStart <= Detail::SteeringDistance(Start, End) || FromStart <= Detail::SteeringDistance(Position, End))
		{
			break;
		}
		++Cursor;
	}

	f32 Remaining = DesiredSpeed * Seconds;
	while (true)
	{
		const auto Target = PointAt(Cursor + 1);
		if (!Detail::FiniteSteeringPoint(Target))
		{
			return {Position, Cursor, 0.f};
		}
		const f32 ToTarget = Detail::SteeringDistance(Position, Target);
		if (Remaining < ToTarget)
		{
			const f32 Share = Remaining / ToTarget;
			Position = {Position.X + (Target.X - Position.X) * Share, Position.Y + (Target.Y - Position.Y) * Share,
				Position.Z + (Target.Z - Position.Z) * Share};
			return {Position, Cursor, DesiredSpeed};
		}
		Remaining -= ToTarget;
		Position = Target;
		if (++Cursor + 1 >= Count)
		{
			return {Position, Cursor, 0.f};
		}
	}
}
}
