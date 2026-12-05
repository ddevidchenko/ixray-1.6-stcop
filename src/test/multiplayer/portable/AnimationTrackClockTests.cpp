#include "../../../Include/xrRender/AnimationTrackClock.h"

#include <cstdio>
#include <vector>

namespace AnimationTrackClockTests
{
namespace
{
bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckFrameOwnership()
{
	AnimationTrackClock Clock;
	std::vector<u32> Elapsed;
	const auto Advance = [&](u32 Milliseconds) {
		Elapsed.push_back(Milliseconds);
		return true;
	};
	const auto Defer = [&](u32 Milliseconds) {
		Elapsed.push_back(Milliseconds);
		return false;
	};
	bool Correct = !Clock.AdvanceTick(1, [] {});
	Correct &= Clock.AdvanceFrame(20, Advance);
	Correct &= !Clock.AdvanceFrame(20, Advance);
	Correct &= !Clock.AdvanceFrame(30, Defer);
	Correct &= Clock.AdvanceFrame(55, [&](u32 Duration) {
		Correct &= !Clock.AdvanceFrame(55, Advance);
		return Advance(Duration);
	});
	return Expect("the frame owner keeps elapsed time until its backend confirms playback",
		Correct && Elapsed == std::vector<u32>{20, 10, 35});
}

bool CheckFixedOwnership()
{
	AnimationTrackClock Clock;
	std::vector<int> Calls;
	const auto Frame = [&](u32 Duration) {
		Calls.push_back(static_cast<int>(Duration));
		return true;
	};
	const auto Tick = [&] { Calls.push_back(-1); };
	bool Correct = Clock.AdvanceFrame(20, Frame);
	Clock.SetFixedPlayback(true, 20);
	Correct &= !Clock.AdvanceFrame(200, Frame);
	Correct &= !Clock.AdvanceTick(0, Tick);
	Correct &= Clock.AdvanceTick(1, [&] {
		Correct &= !Clock.AdvanceTick(1, Tick);
		Tick();
	});
	Clock.SetFixedPlayback(true, 200);
	Correct &= !Clock.AdvanceTick(1, Tick);
	Correct &= Clock.AdvanceTick(2, Tick);
	Correct &= !Clock.AdvanceTick(1, Tick);
	Correct &= !Clock.AdvanceFrame(200, Frame);
	Clock.SetFixedPlayback(false, 220);
	Correct &= !Clock.AdvanceFrame(220, Frame);
	Correct &= Clock.AdvanceFrame(230, Frame);
	Correct &= !Clock.AdvanceTick(3, Tick);
	return Expect("fixed tracks reject frame and repeated tick requests and hand elapsed time back at the transition",
		Correct && Calls == std::vector<int>{20, -1, -1, 10});
}
}

bool Run()
{
	bool Passed = CheckFrameOwnership();
	Passed &= CheckFixedOwnership();
	return Passed;
}
}

