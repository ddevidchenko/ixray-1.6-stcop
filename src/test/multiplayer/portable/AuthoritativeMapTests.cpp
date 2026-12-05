#include "../../../xrGame/Multiplayer/AuthoritativeMap.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace FixedTickPlayerInputTests { bool Run(); }
namespace FixedTickPlayerActionTests { bool Run(); }
namespace ActionResultDeliveryTests { bool Run(); }
namespace WorkerFixedTickDriverTests { bool Run(); }
namespace WorkerEmissionSchedulerTests { bool Run(); }
namespace WorkerMovementTests { bool Run(); }
namespace WorkerBulletAdvanceTests { bool Run(); }
namespace WorkerFirearmExecutionTests { bool Run(); }
namespace WorkerPlayerFirearmTests { bool Run(); }
namespace WorkerMagazineFirearmTests { bool Run(); }

namespace AuthoritativeMapTests
{
namespace
{
using Multiplayer::AuthoritativeMap;
using Multiplayer::FixedStepClock;
using namespace std::chrono_literals;
using Multiplayer::MapLifecycleProbeRequested;
using Multiplayer::MapWorkerRequested;
using Multiplayer::TickPhase;
using Multiplayer::TickPhaseContext;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

bool CheckStartupAndTickOrder()
{
	AuthoritativeMap Map;
	std::string Trace;
	const auto Tick = [&] { Trace += 'T'; };
	const auto Input = [&] { Trace += 'I'; };
	const auto Output = [&] { Trace += 'O'; };
	const auto Open = [&] { Trace += 'A'; return true; };
	bool Passed = Expect("the listener and both tick paths require successful map initialization",
		!Map.OpenAdmission(Open) && !Map.Tick(Tick) && !Map.TickWithClients(Input, Tick, Output) && Trace.empty());
	Passed &= Expect("map initialization runs independently from listener setup", Map.Initialize([&] {
		Trace += 'M';
		return !Map.OpenAdmission(Open) && !Map.Tick(Tick);
	}) && Trace == "M");
	Passed &= Expect("before admission only explicit standalone ticks can advance the map", Map.Tick(Tick) && Map.Tick(Tick) &&
		!Map.TickWithClients(Input, Tick, Output) && Trace == "MTT");
	Passed &= Expect("opening admission preserves the initialized map", Map.OpenAdmission(Open) && !Map.OpenAdmission(Open) &&
		!Map.Initialize(Open) && !Map.Tick(Tick) && Trace == "MTTA");
	Passed &= Expect("legacy clients keep input, authoritative tick and output in their original order", Map.TickWithClients(Input, Tick, Output) && Trace == "MTTAITO");
	Map.Stop();
	Map.Stop();
	Passed &= Expect("a retired map rejects further initialization, admission and ticks", !Map.Tick(Tick) &&
		!Map.TickWithClients(Input, Tick, Output) && !Map.OpenAdmission(Open) && !Map.Initialize(Open) && Trace == "MTTAITO");
	return Passed;
}

bool CheckFailuresAndReentry()
{
	AuthoritativeMap BadMap;
	int Attempts = 0;
	const auto Open = [&] { ++Attempts; return true; };
	const auto Tick = [&] { ++Attempts; };
	bool Passed = Expect("a partial map failure never publishes readiness", !BadMap.Initialize([&] { ++Attempts; return false; }) &&
		!BadMap.OpenAdmission(Open) && !BadMap.Tick(Tick) && !BadMap.Initialize(Open) && Attempts == 1);
	BadMap.Stop();

	AuthoritativeMap Map;
	Passed &= Expect("a failed listener leaves the map available for standalone ticks", Map.Initialize([] { return true; }) &&
		!Map.OpenAdmission([&] { ++Attempts; return false; }) && Map.Tick(Tick) && Attempts == 3);
	bool NestedCallsRejected = false;
	const bool Advanced = Map.Tick([&] {
		NestedCallsRejected = !Map.Tick(Tick) && !Map.OpenAdmission(Open);
		++Attempts;
	});
	Passed &= Expect("the map cannot be advanced twice from one owner callback", Advanced && NestedCallsRejected && Attempts == 4);
	Passed &= Expect("an admission retry cannot expose a half-open transport", Map.OpenAdmission([&] {
		++Attempts;
		return !Map.Tick(Tick) && !Map.TickWithClients(Tick, Tick, Tick) && !Map.OpenAdmission(Open);
	}) && Attempts == 5);
	const bool AdvancedWithClients = Map.TickWithClients([&] {
		NestedCallsRejected = !Map.TickWithClients(Tick, Tick, Tick);
	}, Tick, [] {});
	Passed &= Expect("a nested network callback cannot run a second tick", AdvancedWithClients && NestedCallsRejected && Attempts == 6);
	return Passed;
}

bool CheckStopDuringCallbacks()
{
	AuthoritativeMap StoppingOnLoad;
	bool Passed = Expect("a map stopped during initialization cannot publish as ready", !StoppingOnLoad.Initialize([&] {
		StoppingOnLoad.Stop();
		return true;
	}) && !StoppingOnLoad.Tick([] {}));
	AuthoritativeMap StoppingOnOpen;
	Passed &= Expect("a map stopped while opening cannot publish admission", StoppingOnOpen.Initialize([] { return true; }) &&
		!StoppingOnOpen.OpenAdmission([&] { StoppingOnOpen.Stop(); return true; }) &&
		!StoppingOnOpen.TickWithClients([] {}, [] {}, [] {}));

	AuthoritativeMap StoppingOnInput;
	bool Advanced = false;
	bool Published = false;
	Passed &= Expect("closing during input prevents simulation and publication", StoppingOnInput.Initialize([] { return true; }) &&
		StoppingOnInput.OpenAdmission([] { return true; }) && !StoppingOnInput.TickWithClients([&] { StoppingOnInput.Stop(); },
			[&] { Advanced = true; }, [&] { Published = true; }) && !Advanced && !Published);
	AuthoritativeMap StoppingOnTick;
	Passed &= Expect("closing during a tick skips outgoing client data", StoppingOnTick.Initialize([] { return true; }) &&
		StoppingOnTick.OpenAdmission([] { return true; }) && StoppingOnTick.TickWithClients([] {},
			[&] { StoppingOnTick.Stop(); }, [&] { Published = true; }) && !Published);
	return Passed;
}

bool CheckFixedStepPartitions()
{
	AuthoritativeMap Regular(AuthoritativeMap::TickMode::FixedStep);
	AuthoritativeMap Irregular(AuthoritativeMap::TickMode::FixedStep);
	if (!Regular.Initialize([] { return true; }) || !Irregular.Initialize([] { return true; }))
	{
		return false;
	}
	std::vector<u64> RegularTicks;
	std::vector<u64> IrregularTicks;
	const auto StepRegular = [&](u64 Tick) { RegularTicks.push_back(Tick); return true; };
	const auto StepIrregular = [&](u64 Tick) { IrregularTicks.push_back(Tick); return true; };
	bool Passed = true;
	for (u64 Index = 1; Index <= 25; ++Index)
	{
		const auto RegularFirst = Regular.TickFixed(20ms, StepRegular);
		const auto RegularSecond = Regular.TickFixed(20ms, StepRegular);
		const auto IrregularFirst = Irregular.TickFixed(33ms, StepIrregular);
		const auto IrregularSecond = Irregular.TickFixed(7ms, StepIrregular);
		Passed &= RegularFirst == FixedStepClock::Update{1, 2 * Index - 1, 0ns, 0ns} &&
			RegularSecond == FixedStepClock::Update{1, 2 * Index, 0ns, 0ns} &&
			IrregularFirst == FixedStepClock::Update{1, 2 * Index - 1, 13ms, 0ns} &&
			IrregularSecond == FixedStepClock::Update{1, 2 * Index, 0ns, 0ns};
	}
	Passed = Expect("equal elapsed time with different frame partitions gives exactly 50 ticks with no drift",
		Passed && RegularTicks.size() == 50 && RegularTicks == IrregularTicks);
	Passed &= Expect("a sub-tick remainder is retained to the exact step boundary",
		Irregular.TickFixed(20ms - 1ns, StepIrregular) == FixedStepClock::Update{0, 50, 20ms - 1ns, 0ns} &&
		Irregular.TickFixed(1ns, StepIrregular) == FixedStepClock::Update{1, 51, 0ns, 0ns} &&
		IrregularTicks.size() == 51 && IrregularTicks.back() == 51);
	return Passed;
}

bool CheckFixedStepBudget()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	std::vector<u64> Ticks;
	const auto Step = [&](u64 Tick) { Ticks.push_back(Tick); return true; };
	const auto Partial = Map.TickFixed(15ms, Step);
	const auto Overload = Map.TickFixed(230ms, Step);
	bool Passed = Expect("overload caps accumulated debt at eight ticks before running at most four",
		Partial == FixedStepClock::Update{0, 0, 15ms, 0ns} && Overload == FixedStepClock::Update{4, 4, 80ms, 85ms} &&
		Ticks == std::vector<u64>{1, 2, 3, 4});
	Passed &= Expect("negative elapsed time is rejected without spending due ticks",
		!Map.TickFixed(-1ns, Step) && Ticks == std::vector<u64>{1, 2, 3, 4});
	const auto Drain = Map.TickFixed(0ms, Step);
	const auto Idle = Map.TickFixed(0ms, Step);
	Passed &= Expect("the next update drains retained debt without skipping tick IDs or advancing through discarded time",
		Drain == FixedStepClock::Update{4, 8, 0ns, 0ns} && Idle == FixedStepClock::Update{0, 8, 0ns, 0ns} &&
		Ticks == std::vector<u64>{1, 2, 3, 4, 5, 6, 7, 8});
	const auto ExactlyFull = Map.TickFixed(160ms, Step);
	const auto HugeElapsed = Map.TickFixed(FixedStepClock::Duration::max(), Step);
	Passed &= Expect("the exact debt limit drops no time and a maximum duration cannot overflow the accumulator",
		ExactlyFull == FixedStepClock::Update{4, 12, 80ms, 0ns} &&
		HugeElapsed == FixedStepClock::Update{4, 16, 80ms, FixedStepClock::Duration::max() - 80ms});
	return Passed;
}

bool CheckFixedStepLifecycle()
{
	AuthoritativeMap Manual;
	AuthoritativeMap Failed(AuthoritativeMap::TickMode::FixedStep);
	AuthoritativeMap Fixed(AuthoritativeMap::TickMode::FixedStep);
	const auto Step = [](u64) { return true; };
	int LegacyCalls = 0;
	const auto Legacy = [&] { ++LegacyCalls; };
	bool Passed = Expect("fixed stepping requires an initialized opt-in map",
		!Fixed.TickFixed(20ms, Step) && !Fixed.ResetFixedStepClock() && Manual.Initialize([] { return true; }) &&
		!Manual.TickFixed(20ms, Step) && !Manual.ResetFixedStepClock() &&
		!Failed.Initialize([] { return false; }) && !Failed.TickFixed(20ms, Step));
	Passed &= Expect("fixed mode cannot open legacy admission or take a manual tick",
		Fixed.Initialize([&] { return !Fixed.TickFixed(20ms, Step); }) &&
		!Fixed.OpenAdmission([&] { Legacy(); return true; }) && !Fixed.Tick(Legacy) &&
		!Fixed.TickWithClients(Legacy, Legacy, Legacy) && LegacyCalls == 0);
	Passed &= Expect("rejected startup updates leave the newly initialized clock empty",
		Fixed.TickFixed(0ns, Step) == FixedStepClock::Update{0, 0, 0ns, 0ns});

	bool NestedRejected = true;
	std::vector<u64> TickAttempts;
	const auto Stopped = Fixed.TickFixed(80ms, [&](u64 Tick) {
		TickAttempts.push_back(Tick);
		NestedRejected &= !Fixed.TickFixed(20ms, Step) && !Fixed.ResetFixedStepClock();
		if (Tick == 2)
		{
			Fixed.Stop();
		}
		return true;
	});
	Passed &= Expect("nested updates and reset are rejected and a stop discards debt before any later catch-up tick",
		NestedRejected && Stopped == FixedStepClock::Update{1, 1, 0ns, 0ns} && TickAttempts == std::vector<u64>{1, 2} &&
		!Fixed.TickFixed(20ms, Step) && !Fixed.ResetFixedStepClock());
	return Passed;
}

bool CheckFixedStepCommitAndReset()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	std::vector<u64> TickAttempts;
	const auto Partial = Map.TickFixed(63ms, [&](u64 Tick) {
		TickAttempts.push_back(Tick);
		return Tick == 1;
	});
	bool Passed = Expect("a declined tick never consumes debt or advances the completed tick",
		Partial == FixedStepClock::Update{1, 1, 43ms, 0ns} && TickAttempts == std::vector<u64>{1, 2});
	const auto Retry = Map.TickFixed(0ns, [&](u64 Tick) { TickAttempts.push_back(Tick); return true; });
	Passed &= Expect("a retry starts with the same due tick and retains sub-tick debt",
		Retry == FixedStepClock::Update{2, 3, 3ms, 0ns} && TickAttempts == std::vector<u64>{1, 2, 2, 3});

	const auto Decline = Map.TickFixed(20ms, [](u64) { return false; });
	const bool Reset = Map.ResetFixedStepClock();
	const auto Step = [](u64) { return true; };
	Passed &= Expect("a boundary reset clears due ticks and fractions while keeping the map's tick sequence",
		Decline == FixedStepClock::Update{0, 3, 23ms, 0ns} && Reset &&
		Map.TickFixed(19ms, Step) == FixedStepClock::Update{0, 3, 19ms, 0ns} &&
		Map.TickFixed(1ms, Step) == FixedStepClock::Update{1, 4, 0ns, 0ns});
	return Passed;
}

bool CheckFixedTickPhaseOrder()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	std::vector<TickPhaseContext> Phases;
	std::vector<std::pair<u64, std::size_t>> Publications;
	const auto Execute = [&](TickPhaseContext Context) { Phases.push_back(Context); return true; };
	const auto Publish = [&](u64 Tick) { Publications.emplace_back(Tick, Phases.size()); };
	const auto Part = Map.TickFixedPhases(19ms, Execute, Publish);
	const bool Idle = !Map.TickFixedPhases(-1ns, Execute, Publish) && Phases.empty() && Publications.empty();
	const auto First = Map.TickFixedPhases(1ms, Execute, Publish);
	const auto Overload = Map.TickFixedPhases(180ms, Execute, Publish);
	const auto Drain = Map.TickFixedPhases(0ns, Execute, Publish);

	std::vector<TickPhaseContext> Expected;
	std::vector<std::pair<u64, std::size_t>> ExpectedPublications;
	for (u64 Tick = 1; Tick <= 9; ++Tick)
	{
		Expected.insert(Expected.end(), {
			{TickPhase::Boundary, Tick},
			{TickPhase::Decisions, Tick},
			{TickPhase::Prepare, Tick},
			{TickPhase::Physics, Tick, 1},
			{TickPhase::Physics, Tick, 2},
			{TickPhase::Physics, Tick, 3},
			{TickPhase::PoseHistory, Tick},
			{TickPhase::Weapons, Tick},
			{TickPhase::ResolveAndCommit, Tick},
		});
		ExpectedPublications.emplace_back(Tick, Expected.size());
	}
	bool Passed = Expect("phases run only on due ticks, and catch-up obeys the fixed-step budget",
		Idle && Part == FixedStepClock::Update{0, 0, 19ms, 0ns} && First == FixedStepClock::Update{1, 1, 0ns, 0ns} &&
		Overload == FixedStepClock::Update{4, 5, 80ms, 20ms} && Drain == FixedStepClock::Update{4, 9, 0ns, 0ns});
	Passed &= Expect("each tick runs three ordered physics substeps, commits and publishes before the next tick",
		Phases == Expected && Publications == ExpectedPublications);
	return Passed;
}

bool CheckFixedTickPhaseDependencies()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	int Position = 0;
	int CapturedPosition = 0;
	int CommittedHits = 0;
	bool DoorOpen = false;
	bool CapturedDoorOpen = false;
	bool QueuedFire = true;
	bool Intent = false;
	bool PreparedFire = false;
	bool PendingHit = false;
	std::vector<int> FiringOrigins;
	std::vector<int> PublishedHits;
	const auto Execute = [&](TickPhaseContext Context) {
		switch (Context.Phase)
		{
		case TickPhase::Boundary:
			DoorOpen = Context.Tick != 2;
			if (Context.Tick == 3)
			{
				QueuedFire = false;
			}
			break;
		case TickPhase::Decisions: Intent = QueuedFire; break;
		case TickPhase::Prepare: PreparedFire = Intent; break;
		case TickPhase::Physics: ++Position; break;
		case TickPhase::PoseHistory:
			CapturedPosition = Position;
			CapturedDoorOpen = DoorOpen;
			break;
		case TickPhase::Weapons:
			if (PreparedFire)
			{
				FiringOrigins.push_back(CapturedPosition);
				PendingHit = CapturedDoorOpen;
			}
			break;
		case TickPhase::ResolveAndCommit:
			CommittedHits += PendingHit;
			PendingHit = false;
			break;
		}
		return true;
	};
	const auto Result = Map.TickFixedPhases(60ms, Execute, [&](u64) { PublishedHits.push_back(CommittedHits); });
	return Expect("post-movement fire uses captured blockers, boundary changes clear pending intent, and publication sees committed hits",
		Result == FixedStepClock::Update{3, 3, 0ns, 0ns} && FiringOrigins == std::vector<int>{3, 6} &&
		PublishedHits == std::vector<int>{1, 1, 1});
}

bool CheckFixedTickPhaseInterruptions(TickPhaseContext Failure, std::size_t ExpectedPhaseCalls)
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	std::vector<TickPhaseContext> Phases;
	std::vector<u64> Published;
	const auto Publish = [&](u64 Tick) { Published.push_back(Tick); };
	const auto Deferred = Map.TickFixedPhases(40ms, [&](TickPhaseContext Context) {
		Phases.push_back(Context);
		return false;
	}, Publish);
	bool Passed = Expect("a deferred boundary leaves the same tick due and never publishes",
		Deferred == FixedStepClock::Update{0, 0, 40ms, 0ns} && Phases == std::vector<TickPhaseContext>{{TickPhase::Boundary, 1}} &&
		Published.empty());

	Phases.clear();
	const auto FailDuringTick = [&](TickPhaseContext Context) {
		Phases.push_back(Context);
		return Context != Failure;
	};
	const auto Failed = Map.TickFixedPhases(0ns, FailDuringTick, Publish);
	Passed &= Expect("a late phase failure aborts all remaining phases and prevents replay of partial simulation",
		Failed == FixedStepClock::Update{1, 1, 0ns, 0ns} && Published == std::vector<u64>{1} &&
		Phases.size() == ExpectedPhaseCalls && Phases.front() == TickPhaseContext{TickPhase::Boundary, 1} &&
		Phases.back() == Failure && !Map.TickFixedPhases(20ms, FailDuringTick, Publish));
	return Passed;
}

bool CheckFixedTickPhaseOwnership()
{
	AuthoritativeMap Manual;
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	std::vector<TickPhaseContext> Phases;
	int Publications = 0;
	const auto Execute = [&](TickPhaseContext Context) {
		Phases.push_back(Context);
		if (Context.Phase == TickPhase::Physics && Context.PhysicsSubstep == 2)
		{
			Map.Stop();
		}
		return true;
	};
	const auto Publish = [&](u64) { ++Publications; };
	bool Passed = Expect("a phased update is exclusive to a ready fixed-step map",
		Manual.Initialize([] { return true; }) && !Manual.TickFixedPhases(20ms, Execute, Publish) &&
		!Map.TickFixedPhases(20ms, Execute, Publish) && Phases.empty() && Publications == 0 &&
		Map.Initialize([] { return true; }));
	const auto Stopped = Map.TickFixedPhases(80ms, Execute, Publish);
	Passed &= Expect("stopping inside a physics substep prevents later substeps, commit and publication",
		Stopped == FixedStepClock::Update{0, 0, 0ns, 0ns} && Publications == 0 &&
		Phases == std::vector<TickPhaseContext>{
			{TickPhase::Boundary, 1}, {TickPhase::Decisions, 1}, {TickPhase::Prepare, 1},
			{TickPhase::Physics, 1, 1}, {TickPhase::Physics, 1, 2}} &&
		!Map.TickFixedPhases(20ms, Execute, Publish));
	return Passed;
}

bool CheckFixedTickStopsInPublish()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	std::vector<TickPhaseContext> Phases;
	std::vector<u64> Published;
	bool NestedRejected = false;
	const auto Execute = [&](TickPhaseContext Context) { Phases.push_back(Context); return true; };
	const auto Stopped = Map.TickFixedPhases(80ms, Execute, [&](u64 Tick) {
		Published.push_back(Tick);
		NestedRejected = !Map.TickFixedPhases(20ms, Execute, [](u64) {}) &&
			!Map.TickFixed(20ms, [](u64) { return true; }) && !Map.ResetFixedStepClock();
		Map.Stop();
	});
	return Expect("publication retains the committed tick when it stops the map and cannot start another update",
		Stopped == FixedStepClock::Update{1, 1, 0ns, 0ns} && NestedRejected && Phases.size() == 9 &&
		Published == std::vector<u64>{1} && !Map.TickFixedPhases(20ms, Execute, [](u64) {}));
}

bool CheckWorkerMode()
{
	AuthoritativeMap Map;
	const bool TickFailed = Map.Initialize([] { return true; }) && !Map.Tick([] { return false; }) &&
		Map.Tick([] { return true; });
	return Expect("a failed native worker tick propagates its result and releases the tick guard", TickFailed) &&
		Expect("only an exact unambiguous option selects client-free worker startup",
			MapWorkerRequested("arena/deathmatch/coop_map_worker=1") &&
			!MapWorkerRequested("arena/deathmatch/coop_map_worker=0") &&
			!MapWorkerRequested("arena/deathmatch/coop_map_worker=10") &&
			!MapWorkerRequested("arena/deathmatch/coop_map_worker=1/coop_map_worker=1") &&
			!MapWorkerRequested("arena/deathmatch/coop_map_lifecycle_probe=1"));
}

bool CheckProbeOption()
{
	return Expect("only a complete dedicated-lifecycle option selects the Windows probe",
		MapLifecycleProbeRequested("arena/deathmatch/coop_map_lifecycle_probe=1") &&
		MapLifecycleProbeRequested("arena/deathmatch/coop_map_lifecycle_probe=1/public=0") &&
		!MapLifecycleProbeRequested("coop_map_lifecycle_probe=1/deathmatch/public=0") &&
		!MapLifecycleProbeRequested("arena/deathmatch/xcoop_map_lifecycle_probe=1") &&
		!MapLifecycleProbeRequested("arena/deathmatch/coop_map_lifecycle_probe=10") &&
		!MapLifecycleProbeRequested("arena/deathmatch/coop_map_lifecycle_probe/coop_map_lifecycle_probe=1") &&
		!MapLifecycleProbeRequested("arena/deathmatch/coop_map_lifecycle_probe=1/coop_map_lifecycle_probe=1"));
}
}

bool Run()
{
	bool Passed = CheckStartupAndTickOrder();
	Passed &= CheckFailuresAndReentry();
	Passed &= CheckStopDuringCallbacks();
	Passed &= CheckProbeOption();
	Passed &= CheckWorkerMode();
	Passed &= CheckFixedStepPartitions();
	Passed &= CheckFixedStepBudget();
	Passed &= CheckFixedStepLifecycle();
	Passed &= CheckFixedStepCommitAndReset();
	Passed &= CheckFixedTickPhaseOrder();
	Passed &= CheckFixedTickPhaseDependencies();
	Passed &= CheckFixedTickPhaseInterruptions({TickPhase::Physics, 2, 2}, 14);
	Passed &= CheckFixedTickPhaseInterruptions({TickPhase::ResolveAndCommit, 2}, 18);
	Passed &= CheckFixedTickPhaseOwnership();
	Passed &= CheckFixedTickStopsInPublish();
	Passed &= FixedTickPlayerInputTests::Run();
	Passed &= FixedTickPlayerActionTests::Run();
	Passed &= ActionResultDeliveryTests::Run();
	Passed &= WorkerFixedTickDriverTests::Run();
	Passed &= WorkerEmissionSchedulerTests::Run();
	Passed &= WorkerMovementTests::Run();
	Passed &= WorkerBulletAdvanceTests::Run();
	Passed &= WorkerFirearmExecutionTests::Run();
	Passed &= WorkerPlayerFirearmTests::Run();
	Passed &= WorkerMagazineFirearmTests::Run();
	if (Passed)
	{
		std::puts("Authoritative map lifecycle checks passed");
	}
	return Passed;
}
}

