#include "../../../xrGame/Multiplayer/LocalBotMatch.h"

#include "../../../xrNetServer/Multiplayer/LoopbackListener.h"

#include <cstdio>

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

bool Run()
{
	const auto Command = ServerCommand("w1_arena", "1.0");
	bool Ok = Expect(Command && *Command ==
		"server(w1_arena/deathmatch/ver=1.0/maxplayers=32/public=0/bind=loopback/portsv=0/bots=1) client(127.0.0.1/name=LocalBotServer)",
		"Launch the selected version as a private dedicated DM with an an automatically selected port.");
	Ok &= Expect(!ServerCommand("../other", "1.0") && !ServerCommand("x) client(y", "1.0") &&
		!ServerCommand("w1_arena", "1.0/bots=0") && !ServerCommand("", "1.0") && !ServerCommand("w1_arena", ""),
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
	Match.Begin(1000);
	Log.Add("DM ready: role=remote peer=1 pid=1\nLocal bot match ready: port=24");
	Ok &= Expect(Match.Starting() && Match.Poll(1001, true, Log, false).Next == Action::None,
		"Partial and unrelated records cannot start a client.");
	Log.Add("123\r\n");
	Ok &= Expect(Log.Port() == 24123 && Match.Poll(1002, true, Log, false).Next == Action::Join &&
		Match.Poll(1003, true, Log, false).Next == Action::None, "Join the owned server once after a complete readiness record.");
	Match.JoinFinished(true);
	Ok &= Expect(!Match.Starting() && Match.Poll(1004, true, Log, true).Next == Action::None &&
		Match.Poll(1005, true, Log, false).Next == Action::Stop, "Disconnecting from the owned match stops the child.");

	Match.Begin(0);
	Ok &= Expect(Match.Poll(1, false, Log, false).Failure == Error::ServerExited,
		"A child that exited after logging readiness must never be joined.");
	Match.Begin(0);
	Output Empty;
	Ok &= Expect(Match.Poll(119999, true, Empty, false).Next == Action::None &&
		Match.Poll(120000, true, Empty, false).Failure == Error::Timeout, "An unready server has a bounded startup.");
	Match.Begin(0);
	Output Failure;
	Failure.Add("Local bot match failed: no stalker spawn\n");
	Ok &= Expect(Match.Poll(1, true, Failure, false).Failure == Error::NoStalker, "A navigation-ready map without a stalker cannot pass.");
	Match.Begin(0);
	(void)Match.Poll(1, true, Log, false);
	Match.JoinFinished(false);
	Ok &= Expect(Match.Poll(2, true, Log, false).Failure == Error::JoinFailed, "A failed client join releases the child.");
	Match.Begin(0);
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

