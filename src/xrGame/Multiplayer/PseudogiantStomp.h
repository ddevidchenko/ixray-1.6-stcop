#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <optional>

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

struct StompRecoilTarget
{
	float Stamina = 0.f;
	// The player holds an active item or a device.
	bool Holding = false;
	// The pseudogiant is authored to knock items out of hands.
	bool CanDropWeapon = false;
	// The target is the local player on this level.
	bool LocalActor = false;
	// The level is a map worker.
	bool Worker = false;
	bool GodMode = false;
};

struct StompRecoil
{
	// The stamina left after paying the power.
	std::optional<float> Stamina;
	// The chance that the local player drops what they hold.
	float DropChance = 0.f;
	// The local player plays the kick with empty hands.
	bool Kick = false;

	bool operator==(const StompRecoil&) const = default;
};

// A player with more stamina than the power pays it. A tired local player on an ordinary level may drop what they hold,
// by how much the power exceeds their stamina, or is kicked with empty hands. God mode protects only that player, as
// for telekinetic impacts and the weapon snatch.
[[nodiscard]] constexpr StompRecoil ResolveStompRecoil(float Power, const StompRecoilTarget& Target) noexcept
{
	const bool Local = Target.LocalActor && !Target.Worker;
	if (!Target.CanDropWeapon || (Local && Target.GodMode))
	{
		return {};
	}
	if (Target.Stamina > Power)
	{
		return {Target.Stamina - Power};
	}
	if (!Local)
	{
		return {};
	}
	return Target.Holding ? StompRecoil{std::nullopt, Power - Target.Stamina, false} : StompRecoil{std::nullopt, 0.f, true};
}
} // namespace Multiplayer
