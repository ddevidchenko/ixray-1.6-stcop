#include "../../../xrGame/Multiplayer/SurvivorRestraint.h"

#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

namespace SurvivorRestraintTests
{
namespace
{
using namespace Multiplayer;

constexpr float Pi = std::numbers::pi_v<float>;
constexpr float Degree = Pi / 180.f;
constexpr float Tick = 0.02f;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool Near(float Left, float Right)
{
	return std::fabs(Left - Right) < 1e-5f;
}

bool Near(RestraintView Left, RestraintView Right)
{
	return Near(Left.Yaw, Right.Yaw) && Near(Left.Pitch, Right.Pitch);
}

// The native turn speed for an axis that is Distance radians away.
float NativeSpeed(float Distance)
{
	float Factor = Distance / Pi;
	if (Factor > 0.5f)
	{
		Factor = 1.f - Factor;
	}
	return 0.5f + Factor * 3.5f;
}

bool CheckLock()
{
	SurvivorRestraint Restraint;
	bool Correct = !Restraint.Holder() && Restraint.AllowsWeapons() && !Restraint.Turning();

	// The first monster takes the survivor, and the survivor loses its weapons.
	Correct &= Restraint.Acquire(7) && Restraint.Holder() == u16(7) && !Restraint.AllowsWeapons();

	// Another monster cannot take a held survivor; the holder can ask again.
	Correct &= !Restraint.Acquire(9) && Restraint.Holder() == u16(7);
	Correct &= Restraint.Acquire(7) && Restraint.Holder() == u16(7);

	// Only the holder lets go.
	Restraint.Release(9);
	Correct &= Restraint.Holder() == u16(7);
	Restraint.Release(7);
	Correct &= !Restraint.Holder() && Restraint.AllowsWeapons() && !Restraint.Turning();
	Correct &= Restraint.Acquire(9) && Restraint.Holder() == u16(9);
	return Expect("one monster holds a survivor at a time, and only it lets go", Correct);
}

bool CheckExpiry()
{
	SurvivorRestraint Restraint;
	std::vector<u16> Asked;
	const auto Alive = [&](bool Result) {
		return [&Asked, Result](u16 Id) {
			Asked.push_back(Id);
			return Result;
		};
	};

	// A free survivor asks about no one.
	Restraint.Expire(Alive(false));
	bool Correct = Asked.empty();

	// A living holder keeps the survivor.
	Correct &= Restraint.Acquire(7);
	Restraint.Expire(Alive(true));
	Correct &= Restraint.Holder() == u16(7) && Asked == std::vector<u16>{7};

	// A holder that died or left the level lets go, and another monster can take the survivor.
	Restraint.Expire(Alive(false));
	Correct &= !Restraint.Holder() && Restraint.AllowsWeapons() && Restraint.Acquire(9);
	return Expect("a holder that is no longer alive lets go of the survivor", Correct);
}

bool CheckFreeView()
{
	SurvivorRestraint Restraint;
	const RestraintView View{1.f, 0.2f};

	// A free survivor keeps its view, and a monster that does not hold it cannot aim it.
	Restraint.Look(7, {0.f, 0.f});
	bool Correct = Near(Restraint.Turn(View, Tick), View);

	// A new hold has no look point until the holder gives one.
	Correct &= Restraint.Acquire(7) && Restraint.Turning() && Near(Restraint.Turn(View, Tick), View);

	// Another monster cannot aim a survivor it does not hold.
	Restraint.Look(9, {0.f, 0.f});
	Correct &= Near(Restraint.Turn(View, Tick), View) && Restraint.Turning();
	return Expect("only the holder's look point turns the survivor", Correct);
}

bool CheckSpeed()
{
	bool Correct = true;
	const auto Step = [&](RestraintView Target, RestraintView Expected) {
		SurvivorRestraint Restraint;
		Correct &= Restraint.Acquire(7);
		Restraint.Look(7, Target);
		Correct &= Near(Restraint.Turn({0.f, 0.f}, Tick), Expected);
	};

	// The speed peaks a quarter turn away and slows down near the look point and behind the survivor.
	Step({Pi / 2.f, 0.f}, {NativeSpeed(Pi / 2.f) * Tick, 0.f});
	Step({10.f * Degree, 0.f}, {NativeSpeed(10.f * Degree) * Tick, 0.f});
	Step({170.f * Degree, 0.f}, {NativeSpeed(170.f * Degree) * Tick, 0.f});
	Correct &= Near(NativeSpeed(170.f * Degree), NativeSpeed(10.f * Degree));

	// Each axis turns on its own speed, in both directions.
	Step({-Pi / 2.f, 0.5f}, {-NativeSpeed(Pi / 2.f) * Tick, NativeSpeed(0.5f) * Tick});
	Step({0.f, -0.5f}, {0.f, -NativeSpeed(0.5f) * Tick});
	return Expect("the survivor turns at the native camera speed for each axis", Correct);
}

bool CheckWrap()
{
	bool Correct = true;
	const auto Step = [&](RestraintView View, float TargetYaw, float Expected) {
		SurvivorRestraint Restraint;
		Correct &= Restraint.Acquire(7);
		Restraint.Look(7, {TargetYaw, 0.f});
		Correct &= Near(Restraint.Turn(View, Tick).Yaw, Expected);
	};

	// The survivor turns the short way across the wrap, whatever range the angles come in.
	const float Twenty = NativeSpeed(20.f * Degree) * Tick;
	Step({170.f * Degree, 0.f}, -170.f * Degree, 170.f * Degree + Twenty);
	Step({0.f, 0.f}, 340.f * Degree, -Twenty);
	Step({350.f * Degree, 0.f}, 10.f * Degree, 350.f * Degree + Twenty);
	Step({-3.f * Pi, 0.f}, Pi - 20.f * Degree, -3.f * Pi - Twenty);
	return Expect("the survivor turns the short way across the wrap", Correct);
}

bool CheckArrival()
{
	SurvivorRestraint Restraint;
	bool Correct = Restraint.Acquire(7);

	// A long step stops on the look point instead of passing it.
	Restraint.Look(7, {30.f * Degree, -20.f * Degree});
	RestraintView View = Restraint.Turn({0.f, 0.f}, 10.f);
	Correct &= Near(View, {30.f * Degree, -20.f * Degree}) && Restraint.Turning();

	// The next step finds both axes on the look point.
	View = Restraint.Turn(View, Tick);
	Correct &= Near(View, {30.f * Degree, -20.f * Degree}) && !Restraint.Turning();

	// No time, or time running backwards, moves nothing.
	Restraint.Look(7, {90.f * Degree, 0.f});
	Correct &= Near(Restraint.Turn(View, 0.f), View) && Near(Restraint.Turn(View, -1.f), View);
	return Expect("the survivor stops on the look point", Correct);
}

bool CheckTurned()
{
	SurvivorRestraint Restraint;
	bool Correct = Restraint.Acquire(7);

	// An axis within a degree of the look point counts as turned and does not move.
	Restraint.Look(7, {0.5f * Degree, 30.f * Degree});
	RestraintView View = Restraint.Turn({0.f, 0.f}, Tick);
	Correct &= Near(View.Yaw, 0.f) && View.Pitch > 0.f && Restraint.Turning();

	u32 Steps = 0;
	while (Restraint.Turning() && Steps < 200)
	{
		View = Restraint.Turn(View, Tick);
		++Steps;
	}
	Correct &= !Restraint.Turning() && std::fabs(View.Pitch - 30.f * Degree) <= Degree;

	// Once turned, the survivor stays turned while it keeps following a moving look point.
	Restraint.Look(7, {90.f * Degree, 30.f * Degree});
	const RestraintView Followed = Restraint.Turn(View, Tick);
	Correct &= !Restraint.Turning() && Followed.Yaw > View.Yaw;

	// The holder asking again keeps its hold as it is.
	Correct &= Restraint.Acquire(7) && !Restraint.Turning() && Restraint.Turn(Followed, Tick).Yaw > Followed.Yaw;

	// A new hold turns from the start again, with no look point.
	Restraint.Release(7);
	Correct &= Restraint.Acquire(9) && Restraint.Turning() && Near(Restraint.Turn(Followed, Tick), Followed);
	return Expect("each axis turns once per hold, and the survivor keeps following", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckLock();
	Passed &= CheckExpiry();
	Passed &= CheckFreeView();
	Passed &= CheckSpeed();
	Passed &= CheckWrap();
	Passed &= CheckArrival();
	Passed &= CheckTurned();
	if (Passed)
	{
		std::puts("Survivor restraint checks passed");
	}
	return Passed;
}
} // namespace SurvivorRestraintTests
