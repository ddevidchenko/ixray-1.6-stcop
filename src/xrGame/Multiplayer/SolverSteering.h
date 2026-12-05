#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cmath>

namespace Multiplayer::SolverSteering
{
constexpr f32 WalkVerticalTolerance = 0.23f;

inline bool ReachedGroundWaypoint(f64 HorizontalSquared, f64 VerticalDistance) noexcept
{
	constexpr f32 HorizontalTolerance = 0.14f;
	return HorizontalSquared <= HorizontalTolerance * HorizontalTolerance &&
		std::abs(VerticalDistance) <= WalkVerticalTolerance;
}

inline f32 SteeringSpeed(f32 Requested, f32 Distance, f32 FootRadius, f32 FixedStep) noexcept
{
	if (!(FixedStep > 0.f))
	{
		return 0.f;
	}
	return std::min({Requested, Distance * 6.f, FootRadius * 0.5f / FixedStep});
}
}
