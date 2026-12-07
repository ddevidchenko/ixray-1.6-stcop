#include "../../../xrGame/Multiplayer/BloodsuckerVampire.h"

#include <cmath>
#include <cstdio>

namespace BloodsuckerVampireTests
{
namespace
{
using namespace Multiplayer;

constexpr float Tick = 0.02f;
constexpr float Frame = 1.f / 60.f;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

// The steps of Seconds each after which Hunger first wants to feed, or -1 within Limit steps.
int StepsUntilWanted(float Speed, float Seconds, int Limit)
{
	VampireHunger Hunger;
	for (int Step = 1; Step <= Limit; ++Step)
	{
		Hunger.Grow(Speed, Seconds);
		if (Hunger.Wants())
		{
			return Step;
		}
	}
	return -1;
}

bool CheckRoles()
{
	// A single-player level holds its own player through the input handler and presents the grasp there.
	const VampireRoles Single = ResolveVampireRoles(true, false);
	bool Correct = Single.Hold == VampireHold::InputHandler && Single.PresentHere && !Single.Broadcast;

	// A legacy server holds its client's actor through the input handler, and the client presents the grasp.
	const VampireRoles Legacy = ResolveVampireRoles(false, false);
	Correct &= Legacy.Hold == VampireHold::InputHandler && !Legacy.PresentHere && Legacy.Broadcast;

	// A worker restrains the survivor it simulates. It has no player of its own, and no co-op client hears it yet.
	const VampireRoles Worker = ResolveVampireRoles(false, true);
	Correct &= Worker.Hold == VampireHold::Restraint && !Worker.PresentHere && !Worker.Broadcast;
	return Expect("single player presents the grasp, a legacy server broadcasts it, and a worker restrains its survivor", Correct);
}

bool CheckGrowth()
{
	VampireHunger Hunger;
	bool Correct = !Hunger.Wants() && Hunger.Value() == 0.f;

	// The hunger grows by its speed for each second.
	Hunger.Grow(0.1f, 2.f);
	Correct &= std::fabs(Hunger.Value() - 0.2f) < 1e-6f && !Hunger.Wants();

	// No time and time running backwards leave it as it is.
	Hunger.Grow(0.1f, 0.f);
	Hunger.Grow(0.1f, -5.f);
	Correct &= std::fabs(Hunger.Value() - 0.2f) < 1e-6f;

	// It fills up and stays full.
	Hunger.Grow(0.1f, 9.f);
	Correct &= Hunger.Wants() && Hunger.Value() == 1.f;
	Hunger.Grow(0.1f, 100.f);
	Correct &= Hunger.Wants() && Hunger.Value() == 1.f;

	// Feeding empties it.
	Hunger.Satisfy();
	Correct &= !Hunger.Wants() && Hunger.Value() == 0.f;
	return Expect("the hunger grows by its speed per second, ignores no time and earlier time, fills up and empties when fed", Correct);
}

bool CheckNativeEpsilon()
{
	// The native want compares the hunger with full within EPS, so a sum that falls a rounding error short still wants.
	VampireHunger Short;
	Short.Grow(1.f, 1.f - 5e-6f);
	VampireHunger Shorter;
	Shorter.Grow(1.f, 1.f - 5e-5f);
	return Expect("the hunger wants within the native epsilon of full and not before", Short.Wants() && !Shorter.Wants());
}

bool CheckSpeeds()
{
	// A hunger without speed never wants; a negative speed never drains it below empty.
	VampireHunger Still;
	Still.Grow(0.f, 1000.f);
	VampireHunger Negative;
	Negative.Grow(-1.f, 10.f);
	return Expect("a hunger without speed never wants, and a negative speed keeps it empty",
		!Still.Wants() && Still.Value() == 0.f && !Negative.Wants() && Negative.Value() == 0.f);
}

bool CheckTicks()
{
	// The shipped Call of Pripyat speed fills the hunger after 10 s, which is 500 ticks of 20 ms, within one tick.
	const int Ticks = StepsUntilWanted(0.1f, Tick, 1000);
	// Call of Chernobyl's speed fills it after 5 s.
	const int FastTicks = StepsUntilWanted(0.2f, Tick, 1000);
	return Expect("the shipped hunger speeds want after 10 s and 5 s of worker ticks",
		Ticks >= 499 && Ticks <= 501 && FastTicks >= 249 && FastTicks <= 251);
}

bool CheckPartitions()
{
	// Frames and ticks fill the hunger at the same moment, within one step of either.
	const int Ticks = StepsUntilWanted(0.1f, Tick, 1000);
	const int Frames = StepsUntilWanted(0.1f, Frame, 1000);
	const float TickTime = float(Ticks) * Tick;
	const float FrameTime = float(Frames) * Frame;
	return Expect("frames and worker ticks fill the hunger at the same moment within one step",
		Ticks > 0 && Frames > 0 && std::fabs(TickTime - FrameTime) <= Frame + Tick);
}
}

bool Run()
{
	bool Passed = CheckRoles();
	Passed &= CheckGrowth();
	Passed &= CheckNativeEpsilon();
	Passed &= CheckSpeeds();
	Passed &= CheckTicks();
	Passed &= CheckPartitions();
	if (Passed)
	{
		std::puts("Bloodsucker vampire checks passed");
	}
	return Passed;
}
}
