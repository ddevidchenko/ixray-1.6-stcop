#pragma once

#include <optional>

namespace Multiplayer
{
struct MonsterHitRecoilTarget
{
	float Stamina = 0.f;
	// The player holds an active item or a device.
	bool Holding = false;
	// The monster is authored to knock items out of hands.
	bool CanDropWeapon = false;
	// The target is the local player on this level.
	bool LocalActor = false;
	// The level is a map worker.
	bool Worker = false;
	bool GodMode = false;
};

struct MonsterHitRecoil
{
	// The stamina left after paying the power.
	std::optional<float> Stamina;
	// The chance that the local player drops what they hold.
	float DropChance = 0.f;
	// The local player plays the kick with empty hands.
	bool Kick = false;

	bool operator==(const MonsterHitRecoil&) const = default;
};

// A player that a monster's melee, jump or stomp hits with more stamina than the hit power pays it. A tired local
// player on an ordinary level may drop what they hold, by how much the power exceeds their stamina, or is kicked with
// empty hands. God mode protects only that player, as for telekinetic impacts and the weapon snatch.
[[nodiscard]] constexpr MonsterHitRecoil ResolveMonsterHitRecoil(float Power, const MonsterHitRecoilTarget& Target) noexcept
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
	return Target.Holding ? MonsterHitRecoil{std::nullopt, Power - Target.Stamina, false} : MonsterHitRecoil{std::nullopt, 0.f, true};
}

struct ControllerStaminaHit
{
	// The stamina left after the drain.
	std::optional<float> Stamina;
	// The local player drops what they hold.
	bool Drop = false;

	bool operator==(const ControllerStaminaHit&) const = default;
};

// The controller's melee drains its authored stamina hit from a player before the shared recoil, whether or not the
// monster knocks items out of hands. A local player on an ordinary level left with less stamina than the hit drops what
// they hold. God mode protects only that player.
[[nodiscard]] constexpr ControllerStaminaHit ResolveControllerStaminaHit(float StaminaHit, const MonsterHitRecoilTarget& Target) noexcept
{
	const bool Local = Target.LocalActor && !Target.Worker;
	if (Local && Target.GodMode)
	{
		return {};
	}
	const float Left = Target.Stamina > StaminaHit ? Target.Stamina - StaminaHit : 0.f;
	return {Left, Local && Target.Holding && Left < StaminaHit};
}
} // namespace Multiplayer
