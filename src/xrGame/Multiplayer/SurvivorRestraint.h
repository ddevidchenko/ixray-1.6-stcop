#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace Multiplayer
{
// A survivor's view as the worker aims it: the direction is setHP(Yaw, Pitch).
struct RestraintView
{
	float Yaw = 0.f;
	float Pitch = 0.f;
};

// A monster holding a worker survivor, the way CControlledActor holds the local player.
// The holder takes the survivor's movement, weapons and view, and turns the view toward its look point.
class SurvivorRestraint
{
public:
	[[nodiscard]] std::optional<u16> Holder() const noexcept { return CurrentHolder; }
	[[nodiscard]] bool AllowsWeapons() const noexcept { return !CurrentHolder; }

	// The view has not yet reached the look point on both axes during this hold.
	[[nodiscard]] bool Turning() const noexcept { return CurrentHolder && !(TurnedYaw && TurnedPitch); }

	// Takes a free survivor; the holder asking again keeps its hold as it is.
	[[nodiscard]] bool Acquire(u16 Monster) noexcept
	{
		if (CurrentHolder)
		{
			return *CurrentHolder == Monster;
		}
		CurrentHolder = Monster;
		Target.reset();
		TurnedYaw = false;
		TurnedPitch = false;
		return true;
	}

	void Release(u16 Monster) noexcept
	{
		if (CurrentHolder == Monster)
		{
			CurrentHolder.reset();
			Target.reset();
		}
	}

	// Lets go when the holder died or left the level without releasing.
	template <class IsAlive>
	void Expire(IsAlive&& Alive) noexcept
	{
		if (CurrentHolder && !Alive(*CurrentHolder))
		{
			Release(*CurrentHolder);
		}
	}

	void Look(u16 Monster, RestraintView Point) noexcept
	{
		if (CurrentHolder == Monster)
		{
			Target = Point;
		}
	}

	// Turns View toward the look point over Seconds, like CControlledActor::update_turn.
	[[nodiscard]] RestraintView Turn(RestraintView View, float Seconds) noexcept
	{
		if (!CurrentHolder || !Target)
		{
			return View;
		}
		const float Step = std::max(Seconds, 0.f);
		View.Yaw = TurnAxis(View.Yaw, Target->Yaw, Step, TurnedYaw);
		View.Pitch = TurnAxis(View.Pitch, Target->Pitch, Step, TurnedPitch);
		return View;
	}

private:
	static constexpr float Pi = std::numbers::pi_v<float>;
	static constexpr float SpeedMin = 0.5f;
	static constexpr float SpeedMax = 4.f;
	static constexpr float Epsilon = Pi / 180.f;

	// The signed short way from From to To, in [-Pi, Pi].
	[[nodiscard]] static float ShortWay(float From, float To) noexcept
	{
		return std::remainder(To - From, 2.f * Pi);
	}

	// The native speed peaks a quarter turn away, and the step stops on the look point.
	[[nodiscard]] static float TurnAxis(float Current, float Wanted, float Seconds, bool& Turned) noexcept
	{
		const float Way = ShortWay(Current, Wanted);
		const float Distance = std::fabs(Way);
		if (Distance <= Epsilon)
		{
			Turned = true;
			return Current;
		}
		const float Factor = std::min(Distance, Pi - Distance) / Pi;
		const float Speed = SpeedMin + Factor * (SpeedMax - SpeedMin);
		return Current + std::copysign(std::min(Speed * Seconds, Distance), Way);
	}

	std::optional<u16> CurrentHolder;
	std::optional<RestraintView> Target;
	bool TurnedYaw = false;
	bool TurnedPitch = false;
};
}
