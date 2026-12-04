#include "../../../xrGame/Multiplayer/LocalBotMatch.h"
#include "../../../xrGame/Multiplayer/LocalBotPlacement.h"
#include "../../../xrGame/Multiplayer/LocalBotProfile.h"

#include "../../../xrNetServer/Multiplayer/LoopbackListener.h"

#include <cstdio>
#include <limits>

namespace LocalBotMatchTests
{
using namespace Multiplayer::LocalBotMatch;

bool Expect(bool Passed, const char* Description)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Passed;
}

static bool BotCount()
{
	bool Ok = Expect(ParseBotSettings("arena/deathmatch/bots=1/bot_count=31", true) == BotSettings{31} &&
		ParseBotSettings("arena/deathmatch/bot_count=1", true) == BotSettings{1} &&
		ParseBotSettings("arena/deathmatch/bots=1", false) == BotSettings{0} &&
		ParseBotSettings("arena/deathmatch/hname=bot_count=4", true) == BotSettings{},
		"The accepted count is one through 31 and omission keeps authored spawning.");
	for (const xr_string_view Bad : {"", "0", "32", "65536", "-1", "+2", "2x", "2.0", "4/bot_count=4"})
	{
		std::string Options = "arena/deathmatch/bot_count=";
		Options += Bad;
		Ok &= Expect(!ParseBotSettings(Options, true), "Malformed, duplicate and out-of-range counts fail.");
	}
	Ok &= Expect(!ParseBotSettings("arena/deathmatch/bot_count", true) &&
		!ParseBotSettings("arena/deathmatch/bot_count=4", false),
		"An explicit count is available only for private bot-enabled dedicated Deathmatch.");
	Ok &= Expect(!ServerCommand("arena", "1.0", 0) && !ServerCommand("arena", "1.0", 32),
		"The launcher enforces the same range as the server.");
	return Ok;
}

static bool Placement()
{
	constexpr u32 None = u32(-1);
	const xr_array<WalkNode, 7> Grid{{
		{{0.f, 0.f, 0.f}, {1, 3, 5, None}},
		{{2.f, 0.f, 0.f}, {0, 2, None, None}},
		{{4.f, 0.f, 0.f}, {1, 6, None, None}},
		{{0.f, 0.f, 3.f}, {None, 4, None, None}},
		{{0.f, 0.f, 6.f}, {3, None, None, None}},
		{{0.f, 0.f, -3.f}, {0, None, None, None}},
		{{4.f, 3.f, 0.f}, {2, None, None, None}},
	}};
	const auto Standing = [&](u32 Node) -> std::optional<WalkNode>
	{
		return Node < Grid.size() && Node != 5 ? std::optional{Grid[Node]} : std::nullopt;
	};
	const Anchor Authored[]{{0, {.1f, 0.f, 0.f}}, {1, {2.f, 0.f, 0.f}}};
	const Point Human[]{{2.1f, 0.f, 0.f}};
	constexpr Separation Clearance{1.5f, 1.8f};
	const auto One = PlanSpawns(1, Authored, {}, Clearance, 16, Standing);
	bool Ok = Expect(One && *One == std::vector<SpawnSlot>{{0, 0, Authored[0].Feet, true}},
		"A smaller roster keeps the first usable authored spawn placement.");
	const auto Two = PlanSpawns(2, Authored, {}, Clearance, 16, Standing);
	Ok &= Expect(Two && Two->size() == 2 && (*Two)[1] == SpawnSlot{1, 1, Authored[1].Feet, true},
		"Use each safe authored spawn before making copies.");
	const auto Extra = PlanSpawns(3, Authored, Human, Clearance, 16, Standing);
	Ok &= Expect(Extra && *Extra == std::vector<SpawnSlot>{{0, 0, Authored[0].Feet, true},
		{0, 2, Grid[2].Feet, false}, {0, 6, Grid[6].Feet, false}},
		"Extra bots use connected standing positions, exclude nearby player spawns, and may use a separated floor.");
	Ok &= Expect(!PlanSpawns(4, Authored, Human, Clearance, 16, Standing),
		"One-way, disconnected and crouch-only nodes cannot satisfy a slot, so an incomplete roster fails.");
	const Anchor Coincident[]{{0, Authored[0].Feet}, {0, Authored[0].Feet}};
	const auto Distinct = PlanSpawns(2, Coincident, {}, Clearance, 16, Standing);
	Ok &= Expect(Distinct && Distinct->size() == 2 && !(*Distinct)[1].Authored && (*Distinct)[1].Node == 1,
		"Duplicate authored anchors cannot create overlapping bodies.");
	Ok &= Expect(!PlanSpawns(2, xr_span(Authored).first(1), Human, Clearance, 2, Standing),
		"A bounded search fails without returning an incomplete layout.");
	const Anchor Invalid[]{{0, {std::numeric_limits<f32>::quiet_NaN(), 0.f, 0.f}}, {5, Grid[5].Feet}};
	Ok &= Expect(!PlanSpawns(1, {}, {}, Clearance, 16, Standing) && !PlanSpawns(1, Invalid, {}, Clearance, 16, Standing),
		"Without an authored or fallback start, no roster can be placed.");
	const u32 Fallback[]{0, 0, None, 5};
	const Point Starter[]{{0.f, 0.1f, 0.f}};
	const auto BuiltIn = PlanSpawns(3, {}, Starter, Clearance, 16, Standing, Fallback);
	Ok &= Expect(BuiltIn && *BuiltIn == std::vector<SpawnSlot>{{{}, 1, Grid[1].Feet, false},
		{{}, 2, Grid[2].Feet, false}, {{}, 6, Grid[6].Feet, false}},
		"A reusable profile fills from distinct standing nodes without treating player starts as authored bots.");
	const u32 Disconnected[]{3};
	Ok &= Expect(PlanSpawns(1, Authored, Starter, Clearance, 16, Standing, Disconnected) ==
		PlanSpawns(1, Authored, Starter, Clearance, 16, Standing),
		"Authored stalkers take precedence over a reusable profile.");
	Ok &= Expect(!PlanSpawns(4, {}, Starter, Clearance, 16, Standing, Fallback) &&
		!PlanSpawns(3, {}, Starter, Clearance, 1, Standing, Fallback),
		"The fallback respects disconnection, the search budget and the full roster requirement.");
	using Multiplayer::StalkerRole;
	Ok &= Expect(SpawnsStalkerSupplies(ReusableStalkerSection, StalkerRole::Authority) &&
		!SpawnsStalkerSupplies(ReusableStalkerSection, StalkerRole::Replica) &&
		!SpawnsStalkerSupplies(ReusableStalkerSection, StalkerRole::Inactive) &&
		SpawnsStalkerSupplies("stalker", StalkerRole::Replica),
		"The reusable supplies spawn only under authority and ordinary stalkers keep their existing behavior.");
	const auto Restart = PlanSpawns(3, Authored, Human, Clearance, 16, Standing);
	Ok &= Expect(Extra && Restart && *Extra == *Restart, "Resetting a round reconstructs the same roster from authored data.");
	return Ok;
}

static bool BotDifficulty()
{
	constexpr xr_string_view Options = "arena/deathmatch/bot_difficulty=hard/bots=1/bot_count=7";
	bool Ok = Expect(ParseBotSettings(Options, true) == BotSettings{7, Difficulty::Hard} &&
		ParseBotSettings("arena/deathmatch/bot_count=7/bot_difficulty=easy", true) == BotSettings{7, Difficulty::Easy} &&
		ParseBotSettings("arena/deathmatch/bot_count=7", true) == BotSettings{7, Difficulty::Legacy} &&
		ParseBotSettings("arena/deathmatch/hname=bot_difficulty=hard", false) == BotSettings{},
		"Difficulty is explicit, order-independent and private, with legacy behavior when omitted.");
	for (const xr_string_view Invalid : {"bot_difficulty=HARD", "bot_difficulty=harder", "bot_difficulty=0",
		"bot_difficulty=", "bot_difficulty", "bot_difficulty=hard/bot_difficulty=easy"})
	{
		Ok &= Expect(!ParseBotSettings(std::string("arena/deathmatch/bot_count=2/") + std::string(Invalid), true),
			"Only one exact named difficulty can configure a local match.");
	}
	Ok &= Expect(!ParseBotSettings(Options, false) &&
		!ParseBotSettings("arena/deathmatch/bots=1/bot_difficulty=hard", true),
		"Public and uncounted bot matches cannot opt into the local difficulty policy.");
	const auto Hard = ServerCommand("arena", "1.0", 7, Difficulty::Hard);
	Ok &= Expect(Hard && Hard->find("/bot_count=7/bot_difficulty=hard)") != std::string::npos &&
		!ServerCommand("arena", "1.0", 7, Difficulty::Legacy) &&
		!ServerCommand("arena", "1.0", 7, static_cast<Difficulty>(99)),
		"The launcher sends the selected skill and rejects unsupported menu values.");

	Session Match;
	Output HardReady;
	HardReady.Add("Local bot match ready: port=24123 bots=7 difficulty=hard\n");
	Match.Begin(0, 7, Difficulty::Hard);
	Ok &= Expect(Match.Poll(1, true, HardReady, false).Next == Action::Join,
		"The server must confirm both roster and difficulty.");
	Match.Begin(0, 7, Difficulty::Easy);
	Ok &= Expect(Match.Poll(1, true, HardReady, false).Failure == Error::DifficultyMismatch,
		"A child using the wrong skill must not be joined.");
	Output OldCounted;
	OldCounted.Add("Local bot match ready: port=24123 bots=7\n");
	Match.Begin(0, 7, Difficulty::Normal);
	Ok &= Expect(Match.Poll(1, true, OldCounted, false).Failure == Error::DifficultyMismatch,
		"A counted child with no difficulty cannot verify an explicit selection.");
	Output Malformed;
	Malformed.Add("Local bot match ready: port=24123 bots=7 difficulty=easy difficulty=hard\n");
	Ok &= Expect(Malformed.Port() == 0, "A readiness line cannot confirm multiple difficulty values.");
	return Ok;
}

static bool BotReaction()
{
	using Multiplayer::LocalBotMatch::FireReaction;
	FireReaction Easy, Normal, Hard;
	Easy.Reset(Difficulty::Easy);
	Normal.Reset(Difficulty::Normal);
	Hard.Reset(Difficulty::Hard);
	for (auto* Bot : {&Easy, &Normal, &Hard})
	{
		Bot->Observe(200, 1, false);
		Bot->Observe(1000, 1, false);
	}
	bool Ok = Expect(!Easy.AllowsFire() && !Normal.AllowsFire() && !Hard.AllowsFire(),
		"Hidden or unobserved targets cannot start a reaction timer.");
	for (auto* Bot : {&Easy, &Normal, &Hard})
	{
		Bot->Observe(1100, 1, true);
		Bot->Observe(1199, 1, true);
	}
	Ok &= Expect(!Easy.AllowsFire() && !Normal.AllowsFire() && !Hard.AllowsFire(),
		"All profiles have a finite response delay even with repeated observations.");
	for (auto* Bot : {&Easy, &Normal, &Hard})
	{
		Bot->Observe(1200, 1, true);
	}
	Ok &= Expect(!Easy.AllowsFire() && !Normal.AllowsFire() && Hard.AllowsFire(),
		"Hard can fire after 100 ms while Easy and Normal are still reacting.");
	Normal.Observe(1350, 1, true);
	Easy.Observe(1549, 1, true);
	Ok &= Expect(Normal.AllowsFire() && !Easy.AllowsFire(), "Normal responds at 250 ms.");
	Easy.Observe(1550, 1, true);
	Ok &= Expect(Easy.AllowsFire(), "Easy responds at 450 ms.");

	Hard.Observe(1250, 1, false);
	Ok &= Expect(Hard.AllowsFire(), "A settled target can still be suppressed using existing remembered aim.");
	Hard.Observe(1260, 1, true);
	Ok &= Expect(!Hard.AllowsFire(), "Reacquisition starts a new delay.");
	Hard.Observe(1300, 1, false);
	Hard.Observe(1800, 1, false);
	Ok &= Expect(!Hard.AllowsFire(), "A lost target cannot finish a pending reaction while hidden.");
	Hard.Observe(1900, 1, true);
	Hard.Observe(2000, 1, true);
	Hard.Observe(2000, 2, true);
	Ok &= Expect(!Hard.AllowsFire(), "Switching targets resets an already settled fire intent.");
	Hard.Observe(2100, 2, true);
	Hard.Observe(2101, {}, false);
	Ok &= Expect(!Hard.AllowsFire(), "Losing target selection clears a settled intent.");

	Hard.Reset(Difficulty::Hard);
	Hard.Observe(u32(-50), 2, true);
	Hard.Observe(49, 2, true);
	Ok &= Expect(!Hard.AllowsFire(), "Clock wrap cannot cut a reaction short.");
	Hard.Observe(50, 2, true);
	Ok &= Expect(Hard.AllowsFire(), "Clock wrap preserves elapsed reaction time.");
	Hard.Reset(Difficulty::Hard);
	Ok &= Expect(!Hard.AllowsFire(), "Respawning or restarting a round clears previous reaction state.");
	Hard.Reset(Difficulty::Legacy);
	Ok &= Expect(Hard.AllowsFire(), "Existing servers and single-player keep their normal fire control.");
	return Ok;
}

bool Run()
{
	const auto Command = ServerCommand("w1_arena", "1.0", 5);
	bool Ok = BotCount() & Placement() & BotDifficulty() & BotReaction();
	Ok &= Expect(Command && *Command ==
		"server(w1_arena/deathmatch/ver=1.0/maxplayers=32/public=0/bind=loopback/portsv=0/bots=1/bot_count=5/bot_difficulty=normal) client(127.0.0.1/name=LocalBotServer)",
		"Launch the selected version as a private dedicated DM with an automatically selected port.");
	Ok &= Expect(!ServerCommand("../other", "1.0", 1) && !ServerCommand("x) client(y", "1.0", 1) &&
		!ServerCommand("w1_arena", "1.0/bots=0", 1) && !ServerCommand("", "1.0", 1) && !ServerCommand("w1_arena", "", 1),
		"Map and version cannot inject server options or an extra console argument.");
	Ok &= Expect(ClientOptions(54321, "Player One") == "127.0.0.1/port=54321/name=Player One" &&
		ClientOptions(54321, "x/psw=y") == "127.0.0.1/port=54321",
		"Use the reported loopback port and handle unsafe player names with the existing default.");
	Ok &= Expect(MatchesClient("127.0.0.1/port=54321/name=alex", 54321) &&
		!MatchesClient("127.0.0.1/port=5432/name=alex", 54321) &&
		!MatchesClient("192.0.2.1/port=54321", 54321), "Only the launched endpoint owns this session.");

	Ok &= Expect(Multiplayer::UsesLoopbackListener("arena/deathmatch/bind=loopback/portsv=0") &&
		!Multiplayer::UsesLoopbackListener("arena/deathmatch/hname=bind=loopback") &&
		!Multiplayer::UsesLoopbackListener("arena/deathmatch/bind=loopback-extra") &&
		!Multiplayer::UsesLoopbackListener("arena/deathmatch/public=0"),
		"Only an exact loopback bind option can change the listener address.");

	u32 Attempts = 0;
	auto Port = Multiplayer::FindLoopbackPort(16383, [&](u16 Candidate)
	{
		++Attempts;
		return Candidate == 49153;
	});
	Ok &= Expect(Port == 49153 && Attempts == 3, "The private bind search wraps and skips ports that cannot be opened.");
	Attempts = 0;
	Port = Multiplayer::FindLoopbackPort(0, [&](u16)
	{
		++Attempts;
		return false;
	});
	Ok &= Expect(Port == 0 && Attempts == 16, "Port exhaustion has a bounded failure path.");

	Output Invalid;
	for (const xr_string_view Bad : {"0", "-1", "65536", "22 garbage", "1.0"})
	{
		Invalid.Add("Local bot match ready: port=");
		Invalid.Add(Bad);
		Invalid.Add("\n");
	}
	Invalid.Add(std::string(4096, 'x'));
	Invalid.Add("Local bot match ready: port=2020\n");
	Ok &= Expect(Invalid.Port() == 0 && Invalid.Failure() == Error::None, "Malformed and oversized subprocess records are ignored.");
	Invalid.Add("W1 navigation: status=failed map=arena reason=missing level.navlinks\n! Failed to start server.\n");
	Ok &= Expect(Invalid.Failure() == Error::Navigation, "A navigation failure keeps its specific diagnosis.");

	Output Log;
	Session Match;
	Match.Begin(1000, 4);
	Log.Add("DM ready: role=remote peer=1 pid=1\nLocal bot match ready: port=24");
	Ok &= Expect(Match.Starting() && Match.Poll(1001, true, Log, false).Next == Action::None,
		"Partial and unrelated records cannot start a client.");
	Log.Add("123 bots=4 difficulty=normal\r\n");
	Ok &= Expect(Log.Port() == 24123 && Match.Poll(1002, true, Log, false).Next == Action::Join &&
		Match.Poll(1003, true, Log, false).Next == Action::None, "Join the owned server once after a complete readiness record.");
	Match.JoinFinished(true);
	Ok &= Expect(!Match.Starting() && Match.Poll(1004, true, Log, true).Next == Action::None &&
		Match.Poll(1005, true, Log, false).Next == Action::Stop, "Disconnecting from the owned match stops the child.");

	Match.Begin(0, 5);
	Ok &= Expect(Match.Poll(1, true, Log, false).Failure == Error::RosterMismatch,
		"A readiness message cannot join a match with the wrong number of bots.");
	Output Legacy;
	Legacy.Add("Local bot match ready: port=24123\n");
	Match.Begin(0, 4);
	Ok &= Expect(Match.Poll(1, true, Legacy, false).Failure == Error::RosterMismatch,
		"An older process without count evidence cannot verify a counted match.");

	Match.Begin(0, 4);
	Ok &= Expect(Match.Poll(1, false, Log, false).Failure == Error::ServerExited,
		"A child that exited after logging readiness must never be joined.");
	Match.Begin(0, 4);
	Output Empty;
	Ok &= Expect(Match.Poll(119999, true, Empty, false).Next == Action::None &&
		Match.Poll(120000, true, Empty, false).Failure == Error::Timeout, "An unready server has a bounded startup.");
	Match.Begin(0, 4);
	Output NoSpace;
	NoSpace.Add("Local bot match failed: insufficient standing spawn positions\nFailed to start server.\n");
	Ok &= Expect(Match.Poll(1, false, NoSpace, false).Failure == Error::NoSpawnSpace,
		"A narrow map reports insufficient standing positions even if the child has already stopped.");
	Match.Begin(0, 4);
	Output MissingProfile;
	MissingProfile.Add("Local bot match failed: reusable stalker profile unavailable\nFailed to start server.\n");
	Ok &= Expect(Match.Poll(1, false, MissingProfile, false).Failure == Error::ProfileUnavailable,
		"A missing installed profile reports its own failure and the client stays in the menu.");
	Match.Begin(0, 4);
	Output Incomplete;
	Incomplete.Add("Local bot match failed: incomplete bot roster\n");
	Ok &= Expect(Match.Poll(1, true, Incomplete, false).Failure == Error::RosterMismatch,
		"A rejected native spawn cannot yield a partially filled match.");
	Match.Begin(0, 4);
	Output Failure;
	Failure.Add("Local bot match failed: no stalker spawn\n");
	Ok &= Expect(Match.Poll(1, true, Failure, false).Failure == Error::NoStalker, "A navigation-ready map without a stalker cannot pass.");
	Match.Begin(0, 4);
	(void)Match.Poll(1, true, Log, false);
	Match.JoinFinished(false);
	Ok &= Expect(Match.Poll(2, true, Log, false).Failure == Error::JoinFailed, "A failed client join releases the child.");
	Match.Begin(0, 4);
	(void)Match.Poll(1, true, Log, false);
	Match.JoinFinished(true);
	const auto Crash = Match.Poll(2, false, Log, true);
	Ok &= Expect(Crash.Next == Action::Fail && Crash.Failure == Error::ServerExited &&
		Match.Poll(3, false, Log, false).Next == Action::None, "A child crash fails once and cannot leave an active session.");
	if (Ok)
	{
		std::puts("Local bot match checks passed");
	}
	return Ok;
}
}

