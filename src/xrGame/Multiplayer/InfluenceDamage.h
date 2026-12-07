#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <optional>

namespace Multiplayer
{
// A monster aura's authored power falloff.
struct MonsterAuraParams
{
	float Linear = 0.f;
	float Quadratic = 0.f;
	float MaxPower = 0.f;
	float MaxDistance = 0.f;
};

// The aura's power at Distance metres from the monster.
[[nodiscard]] inline float MonsterAuraPower(const MonsterAuraParams& Params, float Distance) noexcept
{
	constexpr float Epsilon = 0.0001f;
	if (Distance > Params.MaxDistance)
	{
		return 0.f;
	}
	if (Distance < Epsilon)
	{
		return Params.Linear > Epsilon || Params.Quadratic > Epsilon ? Params.MaxPower : 0.f;
	}
	// HACK: The native expression reads as quadratic falloff but reduces to the factor itself. Authored balance relies
	// on it.
	const float Power = Params.Linear / Distance + Params.Quadratic / Distance * Distance;
	return Power < Params.MaxPower ? Power : Params.MaxPower;
}

// The periods in which a player takes the damage of injurious materials and monster auras.
class InfluenceDamageCadence
{
public:
	static constexpr u32 PeriodMilliseconds = 100;

	// After a longer gap the schedule restarts this far behind the clock, as natively.
	static constexpr u32 CatchUpMilliseconds = 3 * PeriodMilliseconds;

	// The periods that passed strictly by Now, in milliseconds of the level's perception clock. An earlier clock deals
	// nothing, and the 32-bit clock may wrap.
	[[nodiscard]] u32 Advance(u32 Now) noexcept
	{
		if (!Last)
		{
			Last = Now;
			return 0;
		}
		const s32 Elapsed = static_cast<s32>(Now - *Last);
		if (Elapsed <= static_cast<s32>(PeriodMilliseconds))
		{
			return 0;
		}
		if (Elapsed > static_cast<s32>(CatchUpMilliseconds))
		{
			Last = Now - CatchUpMilliseconds;
		}
		u32 Periods = 0;
		while (static_cast<s32>(Now - *Last) > static_cast<s32>(PeriodMilliseconds))
		{
			*Last += PeriodMilliseconds;
			++Periods;
		}
		return Periods;
	}

private:
	std::optional<u32> Last;
};
} // namespace Multiplayer
