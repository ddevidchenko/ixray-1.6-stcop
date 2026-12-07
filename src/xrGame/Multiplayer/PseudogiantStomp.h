#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>

namespace Multiplayer
{
struct StompParams
{
	// The kick at the pseudogiant's feet.
	float KickDamage = 0.f;
	// The ring the stomp reaches, in metres from the pseudogiant.
	float MinDistance = 0.f;
	float MaxDistance = 0.f;
};

// The kick weakens linearly to nothing at the far edge of the ring and stays within one.
[[nodiscard]] constexpr float StompPower(const StompParams& Params, float Distance) noexcept
{
	if (Params.MaxDistance <= 0.f)
	{
		return 0.f;
	}
	return std::clamp(Params.KickDamage - Params.KickDamage * Distance / Params.MaxDistance, 0.f, 1.f);
}

// The stomp shakes targets on the ground within the ring, edges included.
[[nodiscard]] constexpr bool StompReaches(const StompParams& Params, float Distance, bool Airborne) noexcept
{
	return !Airborne && Distance >= Params.MinDistance && Distance <= Params.MaxDistance;
}
} // namespace Multiplayer
