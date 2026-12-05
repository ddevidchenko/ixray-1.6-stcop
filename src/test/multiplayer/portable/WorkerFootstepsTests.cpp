#include "../../../Include/xrRender/AnimationTrackClock.h"
#include "../../../xrGame/Multiplayer/WorkerCombatScores.h"
#include "../../../xrGame/Multiplayer/WorkerFootsteps.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerSight.h"

#include <array>
#include <cstdio>
#include <limits>
#include <vector>

namespace WorkerFootstepsTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;
using Driver = WorkerFixedTickDriver;
constexpr Driver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };
constexpr std::array Pattern{WorkerFootstepMarker{0, .75f, .9f}, WorkerFootstepMarker{1, .25f, .4f}};

struct Footstep
{
	u32 Foot;
	f32 Power;

	bool operator==(const Footstep&) const = default;
};

constexpr Footstep Left{0, .9f};
constexpr Footstep Right{1, .4f};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

std::vector<Footstep> Cross(WorkerFootstepTrackPosition Before, WorkerFootstepTrackPosition After, f32 Duration,
	u8 Cycles, xr_span<const WorkerFootstepMarker> Markers = Pattern)
{
	std::vector<Footstep> Steps;
	CollectWorkerFootsteps(Before, After, Duration, Cycles, Markers, [&](const WorkerFootstepMarker& Step) {
		Steps.push_back({Step.Foot, Step.Power});
	});
	return Steps;
}

bool CheckMarkers()
{
	bool Passed = Expect("crossed marks play in phase order with the configured foot and power",
		Cross({1, 0, 0.f}, {1, 0, .75f}, 1.f, 1) == std::vector{Right, Left});
	Passed &= Expect("multiple authored cycles use the current playback interval",
		Cross({1, 0, .125f}, {1, 0, .875f}, 1.f, 2) == std::vector{Left, Right, Left});
	Passed &= Expect("an exact mark belongs to the interval that reaches it",
		Cross({1, 0, .125f}, {1, 0, .25f}, 1.f, 1) == std::vector{Right} &&
		Cross({1, 0, .25f}, {1, 0, .5f}, 1.f, 1).empty());
	Passed &= Expect("stopped, rewound and replaced blends cannot replay a footstep",
		Cross({1, 0, .5f}, {1, 0, .5f}, 1.f, 1).empty() &&
		Cross({1, 0, .5f}, {1, 0, .0f}, 1.f, 1).empty() &&
		Cross({1, 0, .125f}, {2, 0, .75f}, 1.f, 1).empty());
	return Passed;
}

bool CheckLoopAndEndpoints()
{
	constexpr std::array Endpoints{WorkerFootstepMarker{0, 1.f, .9f}, WorkerFootstepMarker{1, 0.f, .4f}};
	bool Passed = Expect("the loop counter preserves both sides of a wrap, even at the same sampled phase",
		Cross({1, 4, .5f}, {1, 5, .5f}, 1.f, 1) == std::vector{Left, Right});
	Passed &= Expect("the endpoint of the old loop precedes the zero mark of the new loop",
		Cross({1, 0, .9f}, {1, 1, .125f}, 1.f, 1, Endpoints) == std::vector{Left, Right});
	Passed &= Expect("zero marks play when the new loop first moves, and terminal marks play once",
		Cross({1, 0, .9f}, {1, 1, 0.f}, 1.f, 1, Endpoints) == std::vector{Left} &&
		Cross({1, 1, 0.f}, {1, 1, .125f}, 1.f, 1, Endpoints) == std::vector{Right} &&
		Cross({1, 0, .9f}, {1, 0, 1.f}, 1.f, 1, Endpoints) == std::vector{Left} &&
		Cross({1, 0, 1.f}, {1, 0, 1.f}, 1.f, 1, Endpoints).empty());
	Passed &= Expect("a reused blend starts at its current phase and independent loop counters can wrap",
		Cross({2, 0, .5f}, {2, 0, .8f}, 1.f, 1) == std::vector{Left} &&
		Cross({2, u32(-1), .5f}, {2, 0, .125f}, 1.f, 1) == std::vector{Left});
	return Passed;
}

bool CheckInvalidSamples()
{
	constexpr auto Infinity = std::numeric_limits<f32>::infinity();
	constexpr std::array UnsortedTies{
		WorkerFootstepMarker{2, -1.f, .2f}, WorkerFootstepMarker{1, .5f, .4f},
		WorkerFootstepMarker{0, .5f, .9f}, WorkerFootstepMarker{3, .25f, Infinity}};
	return Expect("malformed intervals and content cannot emit stale marks, and simultaneous feet are ordered",
		Cross({1, 0, 0.f}, {1, 0, Infinity}, 1.f, 1).empty() &&
		Cross({1, 0, 0.f}, {1, 0, .75f}, 0.f, 1).empty() &&
		Cross({1, 0, 0.f}, {1, 0, .75f}, 1.f, 0).empty() &&
		Cross({1, 0, 0.f}, {1, 2, .75f}, 1.f, 1).empty() &&
		Cross({1, 0, 0.f}, {1, 0, .5f}, 1.f, 1, UnsortedTies) == std::vector{Left, Right});
}

struct TickStep
{
	u64 Tick;
	Footstep Step;

	bool operator==(const TickStep&) const = default;
};

std::vector<TickStep> Sample(const std::vector<std::chrono::milliseconds>& Frames, bool& Correct)
{
	constexpr std::array Roster{WorkerCombatant{2, 1}};
	constexpr std::array Markers{WorkerFootstepMarker{0, .5f, .9f}};
	Driver TickDriver(Start);
	AnimationTrackClock Track;
	Track.SetFixedPlayback(true, 0);
	WorkerStalkerSight Sight;
	WorkerFootstepTrackPosition Clip{1, 0, 0.f};
	std::vector<Footstep> Pending;
	std::vector<TickStep> Steps;
	for (const auto Frame : Frames)
	{
		const auto Result = TickDriver.Advance(Start + Frame, false, NoOp, NoOp, NoOp, [](u64, u32) { return true; },
			[&](u64 Tick) {
				return Sight.Run(TickDriver.Authority(), Tick, Roster, [](WorkerCombatant) {}, [] {},
					[&](WorkerCombatant, WorkerStalkerSightStep Step) {
						const auto Before = Clip;
						if (!Track.AdvanceTick(Step.Tick, [&] {
							Clip.Seconds += Step.Seconds * 1.5625f;
							if (Clip.Seconds > .0625f)
							{
								Clip.Seconds -= .0625f;
								++Clip.Loops;
							}
						}))
						{
							return false;
						}
						CollectWorkerFootsteps(Before, Clip, .0625f, 1, Markers, [&](const WorkerFootstepMarker& Mark) {
							Pending.push_back({Mark.Foot, Mark.Power});
						});
						if (Step.Tick == 1)
						{
							// The selector replaces the clip after the first crossing.
							Clip = {2, 0, .015625f};
						}
						return true;
					}, [&](WorkerCombatant, WorkerStalkerSightStep Step) {
						for (const auto& Foot : Pending)
						{
							Steps.push_back({Step.Tick, Foot});
						}
						Pending.clear();
						return true;
					}, [&](WorkerCombatant) {
						Correct &= Pending.empty() && (Tick == 3 || (!Steps.empty() && Steps.back().Tick == Tick));
					});
			}, NoOp, NoOp, NoOp);
		Correct &= Result.has_value();
	}
	return Steps;
}

bool CheckTickOrder()
{
	bool Correct = true;
	const auto Partitioned = Sample({1ms, 19ms, 20ms, 40ms, 59ms, 60ms, 80ms}, Correct);
	const auto CatchUp = Sample({80ms}, Correct);
	return Expect("catch-up and partitioned frames emit the same footsteps across blend replacement before capture",
		Correct && Partitioned == CatchUp && CatchUp == std::vector<TickStep>{{1, Left}, {2, Left}, {4, Left}});
}
}

bool Run()
{
	bool Passed = CheckMarkers();
	Passed &= CheckLoopAndEndpoints();
	Passed &= CheckInvalidSamples();
	Passed &= CheckTickOrder();
	return Passed;
}
}

