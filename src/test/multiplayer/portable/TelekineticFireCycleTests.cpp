#include "../../../xrGame/Multiplayer/TelekineticFireCycle.h"

#include <cstdio>
#include <vector>

namespace TelekineticFireCycleTests
{
namespace
{
using namespace Multiplayer;
using enum TelekineticFireCommand;

constexpr u32 Interval = 50;
// A third of this magazine allows bursts of up to nine shots.
constexpr u32 Magazine = 30;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

TelekineticFireStep Step(u32 Now, bool Working, bool CanShoot = true)
{
	return {Now, CanShoot, Working, Interval, Magazine};
}

// Draws the given shot counts in order and records each limit it was asked for.
class Draws
{
public:
	explicit Draws(std::vector<u32> Counts) : Counts(std::move(Counts)) {}

	u32 operator()(u32 Limit)
	{
		Limits.push_back(Limit);
		return Counts.at(Limits.size() - 1);
	}

	std::vector<u32> Counts;
	std::vector<u32> Limits;
};

bool CheckBursts()
{
	TelekineticFireCycle Cycle;
	Draws Draw({3, 2, 4});
	// A held weapon starts its first burst at once and keeps firing for three shot intervals.
	bool Correct = Cycle.Advance(Step(100, false), Draw) == Start && Cycle.PhaseStart() == 100 && Cycle.NextPhase() == 250;
	Correct &= Cycle.Advance(Step(249, true), Draw) == Hold && Cycle.NextPhase() == 250;
	// The burst ends when it is due and pauses for two shot intervals.
	Correct &= Cycle.Advance(Step(250, true), Draw) == Stop && Cycle.PhaseStart() == 250 && Cycle.NextPhase() == 350;
	Correct &= Cycle.Advance(Step(349, false), Draw) == Hold;
	Correct &= Cycle.Advance(Step(350, false), Draw) == Start && Cycle.NextPhase() == 550;
	Correct &= Draw.Limits == std::vector<u32>{10, 10, 10};
	return Expect("a held weapon alternates bursts and pauses that last whole shot intervals", Correct);
}

bool CheckWeaponStoppedItself()
{
	TelekineticFireCycle Cycle;
	Draws Draw({2, 3});
	bool Correct = Cycle.Advance(Step(0, false), Draw) == Start && Cycle.NextPhase() == 100;
	// An empty or jammed weapon stops on its own. The next due phase starts a new burst instead of a pause.
	Correct &= Cycle.Advance(Step(100, false), Draw) == Start && Cycle.NextPhase() == 250;
	return Expect("a weapon that stopped by itself starts the next burst when the phase is due", Correct);
}

bool CheckCannotShoot()
{
	TelekineticFireCycle Cycle;
	Draws Draw({5, 1});
	bool Correct = Cycle.Advance(Step(0, false), Draw) == Start && Cycle.NextPhase() == 250;
	// Losing the target ends the burst and clears the schedule without drawing.
	Correct &= Cycle.Advance(Step(40, true, false), Draw) == Stop && Cycle.PhaseStart() == 40 && Cycle.NextPhase() == 0;
	Correct &= Cycle.Advance(Step(60, false, false), Draw) == Stop && Draw.Limits.size() == 1;
	// Regaining the target starts a burst at once.
	Correct &= Cycle.Advance(Step(80, false), Draw) == Start && Cycle.NextPhase() == 130;
	return Expect("a weapon that cannot shoot stops, and starts at once when it can shoot again", Correct);
}

bool CheckZeroDraw()
{
	TelekineticFireCycle Cycle;
	Draws Draw({0});
	return Expect("a burst lasts at least one shot interval", Cycle.Advance(Step(10, false), Draw) == Start && Cycle.NextPhase() == 60);
}

bool CheckBurstLimit()
{
	return Expect("bursts draw up to a third of the magazine, and small magazines still draw from two", TelekineticBurstLimit(30) == 10 && TelekineticBurstLimit(31) == 10 && TelekineticBurstLimit(6) == 2 && TelekineticBurstLimit(5) == 2 && TelekineticBurstLimit(0) == 2);
}
} // namespace

bool Run()
{
	bool Passed = CheckBursts();
	Passed &= CheckWeaponStoppedItself();
	Passed &= CheckCannotShoot();
	Passed &= CheckZeroDraw();
	Passed &= CheckBurstLimit();
	if (Passed)
	{
		std::puts("Telekinetic fire cycle checks passed");
	}
	return Passed;
}
} // namespace TelekineticFireCycleTests
