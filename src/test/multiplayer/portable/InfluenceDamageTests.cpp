#include "../../../xrGame/Multiplayer/InfluenceDamage.h"

#include <cmath>
#include <cstdio>

namespace InfluenceDamageTests
{
namespace
{
using namespace Multiplayer;

bool Near(float Actual, float Expected)
{
	return std::fabs(Actual - Expected) < 1e-5f;
}

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckPowerFalloff()
{
	const MonsterAuraParams Linear{1.f, 0.f, 10.f, 5.f};
	// The linear factor falls off with distance, and the power is capped near the monster.
	bool Correct = Near(MonsterAuraPower(Linear, 2.f), 0.5f) && Near(MonsterAuraPower(Linear, 0.5f), 2.f) &&
		Near(MonsterAuraPower(Linear, 0.05f), 10.f);
	// The far edge still counts, and beyond it the aura has no power.
	Correct &= Near(MonsterAuraPower(Linear, 5.f), 0.2f) && MonsterAuraPower(Linear, 5.01f) == 0.f;
	// As natively, the quadratic factor adds itself at every distance instead of falling off.
	const MonsterAuraParams Quadratic{0.f, 0.3f, 1.f, 5.f};
	Correct &= Near(MonsterAuraPower(Quadratic, 0.5f), 0.3f) && Near(MonsterAuraPower(Quadratic, 4.f), 0.3f);
	const MonsterAuraParams Both{1.f, 0.3f, 10.f, 5.f};
	Correct &= Near(MonsterAuraPower(Both, 2.f), 0.8f);
	return Expect("an aura falls off with the linear factor, adds the quadratic factor and is capped", Correct);
}

bool CheckPowerAtMonster()
{
	// A player at the monster takes the maximum power when the aura has a factor.
	bool Correct = Near(MonsterAuraPower({1.f, 0.f, 3.f, 5.f}, 0.f), 3.f) && Near(MonsterAuraPower({0.f, 0.3f, 3.f, 5.f}, 0.00005f), 3.f);
	Correct &= MonsterAuraPower({0.f, 0.f, 3.f, 5.f}, 0.f) == 0.f;
	// An aura without range only reaches a player at the monster.
	Correct &= Near(MonsterAuraPower({1.f, 0.f, 3.f, 0.f}, 0.f), 3.f) && MonsterAuraPower({1.f, 0.f, 3.f, 0.f}, 0.01f) == 0.f;
	return Expect("a player at the monster takes the maximum power of an aura with a factor", Correct);
}

u32 Periods(u32 Step, u32 End)
{
	InfluenceDamageCadence Cadence;
	u32 Count = Cadence.Advance(0);
	for (u32 Now = Step; Now <= End; Now += Step)
	{
		Count += Cadence.Advance(Now);
	}
	return Count;
}

bool CheckPeriods()
{
	InfluenceDamageCadence Cadence;
	// The first reading starts the schedule.
	bool Correct = Cadence.Advance(1000) == 0;
	// A period passes strictly after 100 ms.
	Correct &= Cadence.Advance(1100) == 0 && Cadence.Advance(1120) == 1 && Cadence.Advance(1200) == 0 && Cadence.Advance(1220) == 1;
	return Expect("damage is dealt once per period that has strictly passed", Correct);
}

bool CheckPartitions()
{
	// Steps of up to 200 ms deal the same periods: 20 ms worker ticks, frames and catch-up frames. Longer steps can
	// pass the catch-up limit, because the schedule may run one period behind the clock.
	const u32 Ticks = Periods(20, 3000);
	const bool Correct = Ticks == 29 && Periods(60, 3000) == Ticks && Periods(100, 3000) == Ticks && Periods(200, 3000) == Ticks;
	return Expect("any partition into steps of up to 200 ms deals the same periods", Correct);
}

bool CheckGap()
{
	InfluenceDamageCadence Cadence;
	bool Correct = Cadence.Advance(0) == 0;
	// A gap of more than 300 ms makes up two periods, as natively, and leaves the schedule one period behind.
	Correct &= Cadence.Advance(301) == 2 && Cadence.Advance(301) == 0 && Cadence.Advance(302) == 1 && Cadence.Advance(402) == 1;
	InfluenceDamageCadence Long;
	Correct &= Long.Advance(0) == 0 && Long.Advance(1000) == 2 && Long.Advance(1020) == 1;
	return Expect("a long gap makes up two periods and leaves the schedule one period behind", Correct);
}

bool CheckEarlierClock()
{
	InfluenceDamageCadence Cadence;
	bool Correct = Cadence.Advance(900) == 0;
	// An earlier clock deals nothing and keeps the schedule.
	Correct &= Cadence.Advance(500) == 0 && Cadence.Advance(1000) == 0 && Cadence.Advance(1020) == 1;
	// The 32-bit clock may wrap.
	InfluenceDamageCadence Wrapped;
	Correct &= Wrapped.Advance(0xFFFFFFF0u) == 0 && Wrapped.Advance(0x70u) == 1;
	return Expect("an earlier clock deals no damage, and a wrapped clock keeps counting", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckPowerFalloff();
	Passed &= CheckPowerAtMonster();
	Passed &= CheckPeriods();
	Passed &= CheckPartitions();
	Passed &= CheckGap();
	Passed &= CheckEarlierClock();
	if (Passed)
	{
		std::puts("Influence damage checks passed");
	}
	return Passed;
}
} // namespace InfluenceDamageTests
