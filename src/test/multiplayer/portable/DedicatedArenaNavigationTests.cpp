#include "../../../xrGame/Multiplayer/DedicatedArenaNavigation.h"

#include <cstdio>
#include <vector>

namespace DedicatedArenaNavigationTests
{
using namespace Multiplayer::DedicatedArena;

static bool Expect(const char* Case, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Case);
	}
	return Passed;
}

static bool CheckMode()
{
	bool Ok = Expect("ordinary dedicated DM remains human only",
		ParseMode(true, "arena/deathmatch/portsv=2302") == Mode::HumanOnly);
	Ok &= Expect("dedicated DM accepts explicit bots and explicit human-only mode",
		ParseMode(true, "arena/deathmatch/bots=1/public=0") == Mode::Bots &&
		ParseMode(true, "arena/deathmatch/bots=0") == Mode::HumanOnly);
	Ok &= Expect("existing W1 scripts still request required navigation",
		ParseMode(true, "arena/deathmatch/w1_stalker_navigation=1") == Mode::Bots &&
		ParseMode(true, "arena/deathmatch/w1_stalker_navigation=0") == Mode::HumanOnly);
	Ok &= Expect("malformed or ambiguous bot options cannot silently switch to human-only",
		ParseMode(true, "arena/deathmatch/bots=10") == Mode::Invalid &&
		ParseMode(true, "arena/deathmatch/bots") == Mode::Invalid &&
		ParseMode(true, "arena/deathmatch/bots=0/w1_stalker_navigation=1") == Mode::Invalid &&
		ParseMode(true, "arena/deathmatch/bots=1/bots=1") == Mode::Invalid);
	Ok &= Expect("a non-dedicated or non-DM server cannot enable arena bots",
		ParseMode(false, "arena/deathmatch/bots=1") == Mode::Invalid &&
		ParseMode(false, "arena/artefacthunt/w1_stalker_navigation=1") == Mode::Invalid);
	Ok &= Expect("map names and unrelated options never select bot mode",
		ParseMode(true, "bots=1/deathmatch/ignorebots=1/note=w1_stalker_navigation=1") == Mode::HumanOnly);
	return Ok;
}

static bool CheckStartup()
{
	int Calls = 0;
	const auto Prepare = [&](bool Ready) {
		++Calls;
		return Ready;
	};
	bool Ok = Expect("dedicated bot startup requires its authored navigation",
		PrepareNavigation(Mode::Bots, [&] { return Prepare(true); }) == Startup::Ready && Calls == 1);
	Ok &= Expect("missing or corrupt navigation cannot publish the arena",
		PrepareNavigation(Mode::Bots, [&] { return Prepare(false); }) == Startup::NavigationRejected && Calls == 2);
	Ok &= Expect("human-only DM never consults its optional arena navigation",
		PrepareNavigation(Mode::HumanOnly, [&] { return Prepare(false); }) == Startup::Ready && Calls == 2);
	Ok &= Expect("malformed options leave navigation untouched",
		PrepareNavigation(Mode::Invalid, [&] { return Prepare(true); }) == Startup::InvalidOptions && Calls == 2);
	return Ok;
}

static bool CheckLifetime()
{
	Lifetime Arena;
	bool Ok = Expect("legacy work is permitted when there is no arena",
		!Arena.Loaded() && !Arena.Ready() && Arena.Generation() == 0 && Arena.CanRun(0));
	const auto First = Arena.NextGeneration();
	Arena.Publish();
	Ok &= Expect("publication opens only the new generation",
		First != 0 && Arena.Loaded() && Arena.Ready() && Arena.Generation() == First && Arena.CanRun(First) && !Arena.CanRun(0));

	std::vector<u64> Reads;
	const auto RunDeferred = [&](u64 Ticket)
	{
		if (Arena.CanRun(Ticket))
		{
			Reads.push_back(Ticket);
		}
	};

	Ok &= Expect("stop closes the queue while existing consumers retain their teardown context",
		Arena.Stop() && !Arena.Stop() && Arena.Loaded() && !Arena.Ready());
	RunDeferred(First);
	RunDeferred(0);
	Ok &= Expect("neither arena nor legacy builders can read while an arena closes", Reads.empty());

	Arena.Release();
	RunDeferred(First);
	Ok &= Expect("a freed generation stays rejected in the gap between maps",
		!Arena.Loaded() && !Arena.Ready() && Arena.Generation() == 0 && Reads.empty());
	const auto Replacement = Arena.NextGeneration();
	Arena.Publish();
	RunDeferred(First);
	RunDeferred(Replacement);
	Ok &= Expect("reloading the same map cannot run old callbacks against reused node IDs",
		Replacement != First && Reads == std::vector<u64>{Replacement});

	Arena.Release();
	RunDeferred(Replacement);
	Ok &= Expect("direct teardown invalidates pending work even without a graceful stop",
		Reads == std::vector<u64>{Replacement} && Arena.CanRun(0));
	return Ok;
}

bool Run()
{
	const bool Modes = CheckMode();
	const bool Startup = CheckStartup();
	const bool Reload = CheckLifetime();
	if (Modes && Startup && Reload)
	{
		std::puts("Dedicated arena navigation checks passed");
		return true;
	}
	return false;
}
}

