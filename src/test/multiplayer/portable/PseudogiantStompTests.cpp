#include "../../../xrGame/Multiplayer/PseudogiantStomp.h"

#include <cmath>
#include <cstdio>

namespace PseudogiantStompTests
{
namespace
{
using namespace Multiplayer;

// The shipped pseudogiant: a kick of 0.8 from 2 m to 20 m.
constexpr StompParams Params{0.8f, 2.f, 20.f};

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

bool CheckPower()
{
	// The kick weakens linearly to nothing at the far edge of the ring.
	bool Correct = Near(StompPower(Params, 0.f), 0.8f) && Near(StompPower(Params, 10.f), 0.4f) && Near(StompPower(Params, 15.f), 0.2f);
	Correct &= StompPower(Params, 20.f) == 0.f && StompPower(Params, 30.f) == 0.f;
	// The power stays within one.
	Correct &= StompPower({3.f, 2.f, 20.f}, 0.f) == 1.f && Near(StompPower({3.f, 2.f, 20.f}, 15.f), 0.75f);
	// A ring without a far edge has no kick.
	Correct &= StompPower({0.8f, 0.f, 0.f}, 0.f) == 0.f && StompPower({0.8f, 0.f, -1.f}, 0.f) == 0.f;
	return Expect("the stomp weakens linearly with distance and stays within one", Correct);
}

bool CheckReach()
{
	// The ring includes both edges.
	bool Correct = StompReaches(Params, 2.f, false) && StompReaches(Params, 10.f, false) && StompReaches(Params, 20.f, false);
	Correct &= !StompReaches(Params, 1.99f, false) && !StompReaches(Params, 20.01f, false);
	// A target in the air is not shaken.
	Correct &= !StompReaches(Params, 10.f, true);
	return Expect("the stomp reaches targets on the ground within the authored ring", Correct);
}

} // namespace

bool Run()
{
	bool Passed = CheckPower();
	Passed &= CheckReach();
	if (Passed)
	{
		std::puts("Pseudogiant stomp checks passed");
	}
	return Passed;
}
} // namespace PseudogiantStompTests
