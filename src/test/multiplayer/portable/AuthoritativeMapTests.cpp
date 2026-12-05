#include "../../../xrGame/Multiplayer/AuthoritativeMap.h"

#include <cstdio>
#include <string>

namespace AuthoritativeMapTests
{
namespace
{
using Multiplayer::AuthoritativeMap;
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
	if (Passed)
	{
		std::puts("Authoritative map lifecycle checks passed");
	}
	return Passed;
}
}

