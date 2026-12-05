#include "../../../xrEngine/SchedulerUpdateClock.h"
#include "../../../xrEngine/SoundEventDispatch.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/StalkerAuthority.h"
#include "../../../xrSound/SoundEventQueue.h"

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

bool CheckWeaponDecisionOwnership()
{
	using enum StalkerWeaponPlannerPass;
	bool Passed = Expect("the worker owns both initial and already running NPC weapon plans in fixed ticks",
		ResolveStalkerWeaponPlannerPass(true, false) == FixedTick &&
		ResolveStalkerWeaponPlannerPass(true, true) == FixedTick);
	Passed &= Expect("legacy initialization and running plans keep their distinct owners",
		ResolveStalkerWeaponPlannerPass(false, false) == Scheduler &&
		ResolveStalkerWeaponPlannerPass(false, true) == Frame);
	Passed &= Expect("only a ready, living authority that is still in the world can plan worker weapon actions",
		CanRunWorkerStalkerTick(StalkerRole::Authority, true, true, false) &&
		!CanRunWorkerStalkerTick(StalkerRole::Replica, true, true, false) &&
		!CanRunWorkerStalkerTick(StalkerRole::Inactive, true, true, false) &&
		!CanRunWorkerStalkerTick(StalkerRole::Authority, false, true, false) &&
		!CanRunWorkerStalkerTick(StalkerRole::Authority, true, false, false) &&
		!CanRunWorkerStalkerTick(StalkerRole::Authority, true, true, true));
	return Passed;
}

bool CheckSoundDispatchOwnership()
{
	using enum SoundEventDispatchPass;
	return Expect("ordinary levels dispatch on the frame and workers dispatch on fixed ticks once the level is ready",
		CanDispatchSoundEvents(true, false, Frame) && !CanDispatchSoundEvents(true, false, FixedTick) &&
		!CanDispatchSoundEvents(true, true, Frame) && CanDispatchSoundEvents(true, true, FixedTick) &&
		!CanDispatchSoundEvents(false, false, Frame) && !CanDispatchSoundEvents(false, false, FixedTick) &&
		!CanDispatchSoundEvents(false, true, Frame) && !CanDispatchSoundEvents(false, true, FixedTick));
}

struct SoundPulse
{
	u64 Source;
	float Range;

	bool operator==(const SoundPulse&) const = default;
};

bool CheckSoundPulseRegistration()
{
	using enum SoundEventDispatchPass;
	SoundEventQueue<std::vector<SoundPulse>> Pulses;
	std::vector<SoundPulse> Registered;
	u32 RegistrationPasses = 0;
	const auto Register = [&](const std::vector<SoundPulse>& Batch) {
		++RegistrationPasses;
		Registered.insert(Registered.end(), Batch.begin(), Batch.end());
	};

	Pulses.Push({1, 21.f});
	Pulses.Drain(FixedTick, Register);
	bool Passed = Expect("ordinary sound pulses wait for the audio frame", RegistrationPasses == 0 && Registered.empty());
	Pulses.Drain(Frame, Register);
	Passed &= Expect("the ordinary audio frame registers pulses", RegistrationPasses == 1 && Registered == std::vector<SoundPulse>{{1, 21.f}});

	Registered.clear();
	Pulses.Reset(FixedTick);
	Pulses.Push({3, 30.f});
	Pulses.Push({4, 45.f});
	Pulses.Push({3, 31.f});
	Pulses.Drain(Frame, Register);
	Pulses.Push({4, 46.f});
	Pulses.Drain(Frame, Register);
	Passed &= Expect("worker audio frames leave pending pulses for the tick", RegistrationPasses == 1 && Registered.empty());
	Registered.clear();
	Pulses.CancelSource(3);
	Pulses.Push({3, 36.f});
	Pulses.Drain(FixedTick, Register);
	Pulses.Drain(FixedTick, Register);
	Passed &= Expect("cancellation removes every old pulse for a source and the tick consumes the remaining pulses once",
		Registered == std::vector<SoundPulse>{{4, 45.f}, {4, 46.f}, {3, 36.f}});

	Registered.clear();
	Pulses.Push({3, 12.f});
	Pulses.Reset(FixedTick);
	Pulses.Drain(FixedTick, Register);
	Passed &= Expect("replacing a worker handler discards pending pulses even when the pass stays the same", Registered.empty());
	Registered.clear();
	Pulses.Push({3, 18.f});
	Pulses.Reset(Frame);
	Pulses.Push({5, 23.f});
	Pulses.Drain(FixedTick, Register);
	Pulses.Drain(Frame, Register);
	Passed &= Expect("changing the sound handler discards old pulses and restores frame ownership", Registered == std::vector<SoundPulse>{{5, 23.f}});
	return Passed;
}

class WorkerDecisionsFixture
{
public:
	WorkerDecisionsFixture()
	{
		AudioPulses.Reset(SoundEventDispatchPass::FixedTick);
	}

	void RegisterSounds(SoundEventDispatchPass Pass)
	{
		AudioPulses.Drain(Pass, [this](const std::vector<SoundPulse>& Batch) {
			for (const SoundPulse& Pulse : Batch)
			{
				PendingSounds.push_back(Pulse.Source);
			}
		});
	}

	void DispatchSounds(SoundEventDispatchPass Pass)
	{
		if (CanDispatchSoundEvents(true, true, Pass))
		{
			HeardSounds.insert(HeardSounds.end(), PendingSounds.begin(), PendingSounds.end());
			PendingSounds.clear();
		}
	}

	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused = false)
	{
		return Driver.Advance(Now, Paused, [this](u64 Tick) {
			Visits.push_back({Tick, 0});
			return Tick != FailBoundaryAt;
		}, [this](u64 Tick) {
			return RunWorkerStalkerDecisions([&] {
				const auto Phase = Driver.Authority().ActiveTickPhase();
				Ordered &= Phase == TickPhaseContext{TickPhase::Decisions, Tick};
				Visits.push_back({Tick, 1});
				RegisterSounds(SoundEventDispatchPass::FixedTick);
			}, [&] {
				const auto Phase = Driver.Authority().ActiveTickPhase();
				Ordered &= Phase == TickPhaseContext{TickPhase::Decisions, Tick};
				Visits.push_back({Tick, 2});
				DispatchSounds(SoundEventDispatchPass::FixedTick);
			}, [&] {
				Visits.push_back({Tick, 3});
				SchedulerSounds.push_back(HeardSounds);
				HeardSounds.clear();
				ScheduledGoal = Tick;
				return Tick != FailSchedulerAt;
			}, [&] {
				const auto Phase = Driver.Authority().ActiveTickPhase();
				Ordered &= Phase == TickPhaseContext{TickPhase::Decisions, Tick} && ScheduledGoal == Tick;
				Visits.push_back({Tick, 4});
				WeaponGoal = ScheduledGoal;
			});
		}, [this](u64 Tick) {
			PreparedGoals.push_back(WeaponGoal);
			Visits.push_back({Tick, 5});
			return true;
		}, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [this](u64 Tick) {
			Ordered &= Driver.CompletedTick() == Tick;
			Visits.push_back({Tick, 6});
		});
	}

	WorkerFixedTickDriver Driver{Start};
	std::vector<TickVisit> Visits;
	std::vector<u64> PreparedGoals;
	SoundEventQueue<std::vector<SoundPulse>> AudioPulses;
	std::vector<u64> PendingSounds;
	std::vector<std::vector<u64>> SchedulerSounds;
	u64 FailBoundaryAt = 0;
	u64 FailSchedulerAt = 0;
	bool Ordered = true;

private:
	std::vector<u64> HeardSounds;
	u64 ScheduledGoal = 0;
	u64 WeaponGoal = 0;
};

bool CheckWorkerWeaponDecisions()
{
	WorkerDecisionsFixture Combined;
	WorkerDecisionsFixture Partitioned;
	const std::vector<u64> QueuedSounds{41, 43};
	for (u64 Source : QueuedSounds)
	{
		Combined.AudioPulses.Push({Source, 10.f});
		Partitioned.AudioPulses.Push({Source, 10.f});
	}
	Combined.RegisterSounds(SoundEventDispatchPass::Frame);
	Combined.DispatchSounds(SoundEventDispatchPass::Frame);
	bool Idle = Combined.PendingSounds.empty() && Combined.Advance(Start + 19ms).has_value() &&
		Combined.Advance(Start + 1s, true).has_value();
	Combined.RegisterSounds(SoundEventDispatchPass::Frame);
	Combined.DispatchSounds(SoundEventDispatchPass::Frame);
	Idle &= Combined.Advance(Start + 2s).has_value() && Combined.PendingSounds.empty() && Combined.Visits.empty();
	const auto CatchUp = Combined.Advance(Start + 2060ms);
	bool Stepped = true;
	for (u64 Tick = 1; Tick <= 3; ++Tick)
	{
		Stepped &= Partitioned.Advance(Start + 20ms * Tick).has_value();
	}
	const std::vector<TickVisit> Expected{
		{1, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6},
		{2, 0}, {2, 1}, {2, 2}, {2, 3}, {2, 4}, {2, 5}, {2, 6},
		{3, 0}, {3, 1}, {3, 2}, {3, 3}, {3, 4}, {3, 5}, {3, 6}};
	const bool DecisionsOrdered = Expect("every due tick registers and dispatches sound before scheduling and weapon decisions",
		Idle && Stepped && CatchUp == FixedStepClock::Update{3, 3} && Combined.Ordered && Partitioned.Ordered &&
		Combined.Visits == Expected && Partitioned.Visits == Expected && Combined.PreparedGoals == std::vector<u64>{1, 2, 3} &&
		Partitioned.PreparedGoals == Combined.PreparedGoals);
	const bool SoundsDelivered = Expect("the scheduler sees queued notifications in order on the first due tick across frame partitions",
		Combined.SchedulerSounds == std::vector<std::vector<u64>>{QueuedSounds, {}, {}} &&
		Partitioned.SchedulerSounds == Combined.SchedulerSounds && Combined.PendingSounds.empty() && Partitioned.PendingSounds.empty());
	return DecisionsOrdered && SoundsDelivered;
}

bool CheckSoundDispatchAfterBoundaryFailure()
{
	WorkerDecisionsFixture Host;
	Host.AudioPulses.Push({41, 10.f});
	Host.FailBoundaryAt = 1;
	return Expect("a failed boundary prevents sound registration, dispatch and scheduling",
		!Host.Advance(Start + 20ms) && !Host.Driver.IsReady() && Host.Driver.CompletedTick() == 0 &&
		Host.Visits == std::vector<TickVisit>{{1, 0}} && Host.PendingSounds.empty() && Host.SchedulerSounds.empty());
}

bool CheckWeaponDecisionsAfterSchedulerFailure()
{
	WorkerDecisionsFixture Host;
	Host.FailSchedulerAt = 2;
	const bool FirstCommitted = Host.Advance(Start + 20ms) == FixedStepClock::Update{1, 1};
	Host.AudioPulses.Push({41, 10.f});
	return Expect("scheduler failure follows sound registration and dispatch and prevents NPC decisions and publication",
		FirstCommitted && !Host.Advance(Start + 60ms) && !Host.Driver.IsReady() && Host.Driver.CompletedTick() == 1 &&
		!Host.Advance(Start + 80ms) &&
		Host.Visits == std::vector<TickVisit>{{1, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6}, {2, 0}, {2, 1}, {2, 2}, {2, 3}} &&
		Host.PreparedGoals == std::vector<u64>{1} && Host.PendingSounds.empty() &&
		Host.SchedulerSounds == std::vector<std::vector<u64>>{{}, {41}});
}
}

bool Run()
{
	const bool Handoff = CheckSchedulerHandoff();
	const bool Cadence = CheckWorkerCadence();
	const bool Paused = CheckPauseAndFailure();
	const bool Ownership = CheckWeaponDecisionOwnership();
	const bool Decisions = CheckWorkerWeaponDecisions();
	const bool SchedulerFailure = CheckWeaponDecisionsAfterSchedulerFailure();
	const bool SoundOwnership = CheckSoundDispatchOwnership();
	const bool SoundRegistration = CheckSoundPulseRegistration();
	const bool BoundaryFailure = CheckSoundDispatchAfterBoundaryFailure();
	return CheckExclusiveExecution() && Paused && Handoff && Cadence && Ownership && SoundOwnership && Decisions &&
		SoundRegistration && BoundaryFailure && SchedulerFailure;
}
}

