#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <numbers>
#include <optional>

namespace Multiplayer
{
struct AntiAimDetectionParams
{
	// Aim further than this many radians from the monster raises no detection.
	float MaxAngle = 0.5f;
	// Detection per second gained while aiming straight at the monster.
	float GainSpeed = 1.f;
	// Detection per second always lost.
	float LooseSpeed = 0.1f;
};

// How long a monster with the anti-aim ability has seen one player aim at it. Each update averages the aim of this
// update and the previous one, gains by the square of how close that average is to the monster within the maximum
// angle, and always loses the loose speed. A new target starts unseen, and its first update only records its aim.
// Times are monster milliseconds.
class AntiAimDetection
{
public:
	// Angle is how far the target aims from the monster in radians. CanDetect is false while the target is out of reach.
	void Advance(u32 Now, u16 Target, float Angle, bool CanDetect, const AntiAimDetectionParams& Params) noexcept
	{
		if (Watched_ != Target)
		{
			Reset();
			Watched_ = Target;
		}

		// An earlier or repeated reading measures no time.
		const float Seconds = LastUpdate && Now > *LastUpdate ? float(Now - *LastUpdate) / 1000.f : 0.f;
		LastUpdate = Now;

		if (Params.MaxAngle > 0.f)
		{
			const float Average = std::min(Params.MaxAngle, (Angle + LastAngle) / 2.f);
			const float Relative = (Params.MaxAngle - Average) / Params.MaxAngle;
			const float Speed = CanDetect ? Relative * Relative * Params.GainSpeed : 0.f;
			Level_ = std::clamp(Level_ + (Speed - Params.LooseSpeed) * Seconds, 0.f, 1.f);
		}
		else
		{
			Level_ = std::clamp(Level_ - Params.LooseSpeed * Seconds, 0.f, 1.f);
		}
		LastAngle = Angle;
	}

	// An attack ends: detection starts again from nothing, measured from now against missed aim.
	void Restart(u32 Now) noexcept
	{
		Level_ = 0.f;
		LastAngle = MissedAim;
		LastUpdate = Now;
	}

	// The object left the level, so a later object with its ID starts unseen.
	void Forget(u16 Id) noexcept
	{
		if (Watched_ == Id)
		{
			Reset();
		}
	}

	void Reset() noexcept
	{
		Watched_.reset();
		Level_ = 0.f;
		LastAngle = MissedAim;
		LastUpdate.reset();
	}

	[[nodiscard]] float Level() const noexcept { return Level_; }
	// Another target than the watched one is unseen.
	[[nodiscard]] float LevelOf(u16 Target) const noexcept { return Watched_ == Target ? Level_ : 0.f; }
	[[nodiscard]] std::optional<u16> Watched() const noexcept { return Watched_; }

private:
	static constexpr float MissedAim = std::numbers::pi_v<float>;

	std::optional<u16> Watched_;
	float Level_ = 0.f;
	float LastAngle = MissedAim;
	std::optional<u32> LastUpdate;
};

struct WeaponSnatchParams
{
	// Stamina lost per kilogram of the weapon in hand.
	float WeightToStamina = 0.f;
	// The weapon drops when stamina is below the loss times this factor.
	float DropStaminaFactor = 0.f;
};

struct WeaponSnatchTarget
{
	bool HoldsWeapon = false;
	// The active item sits in a slot it never leaves.
	bool PersistentSlot = false;
	float WeaponWeight = 0.f;
	float Stamina = 0.f;
	// The target is the local player on this level.
	bool LocalActor = false;
	// The level is a map worker.
	bool Worker = false;
	bool GodMode = false;
};

struct WeaponSnatch
{
	float StaminaLoss = 0.f;
	// The local player drops the weapon and plays the kick animation.
	bool Drop = false;

	bool operator==(const WeaponSnatch&) const = default;
};

// The weapon snatch costs a player stamina by the weight of the weapon in hand. Only the local player on an ordinary
// level drops it, and god mode protects only that player, as for telekinetic impacts.
[[nodiscard]] constexpr WeaponSnatch ResolveWeaponSnatch(const WeaponSnatchParams& Params, const WeaponSnatchTarget& Target) noexcept
{
	const bool Local = Target.LocalActor && !Target.Worker;
	if (!Target.HoldsWeapon || (Local && Target.GodMode))
	{
		return {};
	}

	const float Loss = Target.WeaponWeight * Params.WeightToStamina;
	return {Loss, Local && !Target.PersistentSlot && Target.Stamina < Loss * Params.DropStaminaFactor};
}
} // namespace Multiplayer
