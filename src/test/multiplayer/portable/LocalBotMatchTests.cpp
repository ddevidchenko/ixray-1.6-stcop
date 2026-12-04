#include "../../../xrGame/Multiplayer/LocalBotMatch.h"
#include "../../../xrGame/Multiplayer/LocalBotPlacement.h"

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
	bool Ok = Expect(ParseBotCount("arena/deathmatch/bots=1/bot_count=31", true) == 31 &&
		ParseBotCount("arena/deathmatch/bot_count=1", true) == 1 &&
		ParseBotCount("arena/deathmatch/bots=1", false) == 0 &&
		ParseBotCount("arena/deathmatch/hname=bot_count=4", true) == 0,
		"The accepted count is one through 31 and omission keeps authored spawning.");
	for (const xr_string_view Bad : {"", "0", "32", "65536", "-1", "+2", "2x", "2.0", "4/bot_count=4"})
	{
		std::string Options = "arena/deathmatch/bot_count=";
		Options += Bad;
		Ok &= Expect(!ParseBotCount(Options, true), "Malformed, duplicate and out-of-range counts fail.");
	}
	Ok &= Expect(!ParseBotCount("arena/deathmatch/bot_count", true) &&
		!ParseBotCount("arena/deathmatch/bot_count=4", false),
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
		"A traversable arena still needs a finite authored stalker position on a standing node.");
	const auto Restart = PlanSpawns(3, Authored, Human, Clearance, 16, Standing);
	Ok &= Expect(Extra && Restart && *Extra == *Restart, "Resetting a round reconstructs the same roster from authored data.");
	return Ok;
}

bool Run()
{
	const auto Command = ServerCommand("w1_arena", "1.0", 5);
	bool Ok = BotCount() & Placement();
	Ok &= Expect(Command && *Command ==
		"server(w1_arena/deathmatch/ver=1.0/maxplayers=32/public=0/bind=loopback/portsv=0/bots=1/bot_count=5) client(127.0.0.1/name=LocalBotServer)",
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
	Log.Add("123 bots=4\r\n");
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

