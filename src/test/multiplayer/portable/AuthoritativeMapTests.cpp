#include "../../../xrGame/Multiplayer/AuthoritativeMap.h"

#include <cstdio>
#include <string>
#include <vector>

namespace AuthoritativeMapTests
{
namespace
{
using Multiplayer::AuthoritativeMap;
using Multiplayer::FixedStepClock;
using namespace std::chrono_literals;
using Multiplayer::MapLifecycleProbeRequested;
using Multiplayer::MapWorkerRequested;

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
	if (Passed)
	{
		std::puts("Authoritative map lifecycle checks passed");
	}
	return Passed;
}
}

