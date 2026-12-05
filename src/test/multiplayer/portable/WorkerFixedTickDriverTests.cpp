#include "../../../xrEngine/SchedulerUpdateClock.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"

#include <cstdio>
#include <vector>

namespace WorkerFixedTickDriverTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOpPhase = [](u64) { return true; };
static_assert(WorkerFixedTickDriver::PhysicsSubstepSeconds == 1.f / 150.f);

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckSchedulerHandoff()
{
	SchedulerUpdateClock Clock;
	bool Passed = Expect("legacy frame turns read the frame clock before worker ownership",
		Clock.FrameUpdateTime(3900) == 3900 && Clock.CurrentTime(3900) == 3900 &&
		!Clock.AdvanceFixedStep(20));
	Passed &= Expect("one worker takes over the scheduler at its current time",
		Clock.BeginFixedStep(4000) && !Clock.BeginFixedStep(8000) &&
		!Clock.FrameUpdateTime(7000) && Clock.CurrentTime(7000) == 4000);
	Passed &= Expect("only the worker advances scheduling time during ownership",
		Clock.AdvanceFixedStep(20) == 4020 && Clock.AdvanceFixedStep(20) == 4040 &&
		!Clock.FrameUpdateTime(12000) && Clock.CurrentTime(12000) == 4040);
	Clock.EndFixedStep(12000);
	Passed &= Expect("returning to frame turns preserves pending scheduler delays",
		Clock.FrameUpdateTime(12000) == 4040 && Clock.FrameUpdateTime(12015) == 4055 && !Clock.AdvanceFixedStep(20));
	Passed &= Expect("a second worker resumes from the scheduler time after handoff",
		Clock.BeginFixedStep(12100) && Clock.AdvanceFixedStep(20) == 4160);
	return Passed;
}

struct TickVisit
{
	u64 Tick;
	u32 Step;

	bool operator==(const TickVisit&) const = default;
};

bool CheckWorkerCadence()
{
	WorkerFixedTickDriver Driver(Start);
	SchedulerUpdateClock Clock;
	if (!Clock.BeginFixedStep(4000))
	{
		return false;
	}
	std::vector<TickVisit> Visits;
	std::vector<u32> ScheduleTimes;
	bool CommittedBeforePublish = true;
	const auto ApplyBoundary = [&](u64 Tick) {
		Visits.push_back({Tick, 0});
		return true;
	};
	const auto ScheduleTick = [&](u64 Tick) {
		const auto Time = Clock.AdvanceFixedStep(WorkerFixedTickDriver::TickMilliseconds);
		if (!Time || Clock.FrameUpdateTime(9000))
		{
			return false;
		}
		ScheduleTimes.push_back(*Time);
		Visits.push_back({Tick, 1});
		return true;
	};
	const auto PrepareMovement = [&](u64 Tick) {
		Visits.push_back({Tick, 2});
		return true;
	};
	const auto PhysicsStep = [&](u64 Tick, u32 Substep) {
		Visits.push_back({Tick, Substep + 2});
		return true;
	};
	const auto Publish = [&](u64 Tick) {
		CommittedBeforePublish &= Driver.CompletedTick() == Tick;
		Visits.push_back({Tick, 6});
	};

	bool Passed = Expect("a frame with no due tick leaves scheduling and physics untouched",
		Driver.Advance(Start + 19ms, false, ApplyBoundary, ScheduleTick, PrepareMovement, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) == FixedStepClock::Update{0, 0, 19ms, 0ns} &&
		Visits.empty() && ScheduleTimes.empty());
	Passed &= Expect("a due worker tick runs the boundary, schedules and prepares once, advances three substeps and publishes after commit",
		Driver.Advance(Start + 20ms, false, ApplyBoundary, ScheduleTick, PrepareMovement, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) == FixedStepClock::Update{1, 1, 0ns, 0ns} &&
		Visits == std::vector<TickVisit>{{1, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6}} &&
		ScheduleTimes == std::vector<u32>{4020} && CommittedBeforePublish);
	Visits.clear();
	ScheduleTimes.clear();
	const auto Update = Driver.Advance(Start + 120ms, false, ApplyBoundary, ScheduleTick, PrepareMovement, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish);
	std::vector<TickVisit> Expected;
	for (u64 Tick = 2; Tick <= 5; ++Tick)
	{
		for (u32 Step = 0; Step <= 6; ++Step)
		{
			Expected.push_back({Tick, Step});
		}
	}
	Passed &= Expect("four catch-up ticks run their own full scheduler, solver and commit sequence",
		Update == FixedStepClock::Update{4, 5, 20ms, 0ns} && Visits == Expected &&
		ScheduleTimes == std::vector<u32>{4040, 4060, 4080, 4100} && CommittedBeforePublish);
	return Passed;
}

bool CheckPauseAndFailure()
{
	WorkerFixedTickDriver Driver(Start);
	int Scheduled = 0;
	int Steps = 0;
	int Published = 0;
	const auto ScheduleTick = [&](u64) { ++Scheduled; return true; };
	const auto PhysicsStep = [&](u64 Tick, u32 Substep) {
		++Steps;
		return Tick != 2 || Substep != 2;
	};
	const auto Publish = [&](u64) { ++Published; };
	const auto Advance = [&](WorkerFixedTickDriver::TimePoint Now, bool Paused = false) {
		return Driver.Advance(Now, Paused, NoOpPhase, ScheduleTick, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish);
	};
	bool Passed = Expect("pause discards partial tick debt and stops the scheduler and physics",
		Advance(Start + 35ms) == FixedStepClock::Update{1, 1, 15ms, 0ns} &&
		Advance(Start + 40ms, true) == FixedStepClock::Update{0, 1, 0ns, 0ns} &&
		Advance(Start + 2s) == FixedStepClock::Update{0, 1, 0ns, 0ns} &&
		Scheduled == 1 && Steps == 3 && Published == 1);
	Passed &= Expect("a stale outer timestamp cannot rewind worker time",
		!Advance(Start + 1999ms) && Advance(Start + 2019ms) == FixedStepClock::Update{0, 1, 19ms, 0ns});
	Passed &= Expect("a failed substep stops the worker without publishing its partial tick",
		!Advance(Start + 2020ms) && !Advance(Start + 2040ms) &&
		Scheduled == 2 && Steps == 5 && Published == 1 && Driver.CompletedTick() == 1);
	return Passed;
}
bool CheckExclusiveExecution()
{
	WorkerFixedTickDriver Driver(Start);
	int PhysicsCalls = 0;
	int Publishes = 0;
	bool NestedRejected = false;
	const auto PhysicsStep = [&](u64, u32) { ++PhysicsCalls; return true; };
	const auto Publish = [&](u64) { ++Publishes; };
	const auto NoSchedule = [](u64) { return false; };
	const auto FailedSchedule = [&](u64) {
		NestedRejected = !Driver.Advance(Start + 1s, false, NoOpPhase, NoSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish);
		return false;
	};
	bool Passed = Expect("a recursive update and a failed scheduler pass cannot advance physics or publish",
		!Driver.Advance(Start + 20ms, false, NoOpPhase, FailedSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) && NestedRejected &&
		!Driver.IsReady() && !Driver.Advance(Start + 40ms, false, NoOpPhase, NoSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) &&
		PhysicsCalls == 0 && Publishes == 0 && Driver.CompletedTick() == 0);
	WorkerFixedTickDriver Stopped(Start);
	Stopped.Stop();
	Passed &= Expect("worker teardown closes the driver before releasing callback ownership",
		!Stopped.IsReady() && !Stopped.Advance(Start + 20ms, false, NoOpPhase, NoSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) &&
		PhysicsCalls == 0 && Publishes == 0);
	return Passed;
}

}

bool Run()
{
	const bool Handoff = CheckSchedulerHandoff();
	const bool Cadence = CheckWorkerCadence();
	const bool Paused = CheckPauseAndFailure();
	return CheckExclusiveExecution() && Paused && Handoff && Cadence;
}
}

