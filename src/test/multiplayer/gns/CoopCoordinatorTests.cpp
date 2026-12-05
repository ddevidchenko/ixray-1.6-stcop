#include "CoopLanListener.h"
#include "CoopWorkerProcess.h"

#include <SDL3/SDL_init.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

template <class Predicate>
bool Until(u32 Milliseconds, Predicate Ready)
{
	const u64 Deadline = SDL_GetTicks() + Milliseconds;
	do
	{
		if (Ready())
		{
			return true;
		}
		SDL_Delay(2);
	} while (SDL_GetTicks() < Deadline);
	return false;
}

using Client = GnsEndpoint<LanRuntime::Lease>;

bool Connect(LanRuntime& Runtime, Client& Peer, const SteamNetworkingIPAddr& Address)
{
	SteamNetworkingErrMsg Error{};
	return Peer.OpenClient(Runtime.AcquireServer(Error), Address, {}).has_value();
}

bool Connected(const Client& Peer)
{
	const auto View = Peer.Get();
	SteamNetConnectionInfo_t Info{};
	return View.Sockets->GetConnectionInfo(View.Connection, &Info) && Info.m_eState == k_ESteamNetworkingConnectionState_Connected;
}

bool CheckListener(const char* Executable)
{
	LanRuntime Runtime;
	LanListener Listener(Runtime);
	SteamNetworkingIPAddr Loopback{};
	Loopback.SetIPv4(0x7f000001, 0);
	if (!Expect("the coordinator opens one direct-IP endpoint and reports its bound address",
		Listener.Open(Loopback) && Listener.Address() && Listener.Address()->m_port && !Listener.Open(Loopback)))
	{
		return false;
	}
	const auto Address = *Listener.Address();
	LanListener Contender(Runtime);
	bool Passed = Expect("a second listener cannot take the live UDP port",
		!Contender.Open(Address) && !Contender.Address() && Listener.Address() == Address);

	constexpr MapWorker Identity{0, 1};
	constexpr WorkerCommand Activation{{{51, 1}, 19, 1}, 0, WorkerOperation::Activate, {Identity, 1}, 0, 6};
	const char* Args[]{Executable, "--silent-worker", nullptr};
	WorkerProcess Worker(Identity, Args, 100);
	const SnapshotPayload Payload(MaxSnapshotPayload, 0x5a);
	if (!Expect("beginning a worker exchange returns without waiting for the worker to read its payload",
		Worker.Pid() && Worker.BeginExchange(Activation, 15000, Payload) && !Worker.BeginExchange(Activation, 15000) &&
		Worker.PollExchange().Status == WorkerExchangeStatus::Pending))
	{
		return false;
	}

	Client A, B;
	if (!Expect("two direct-IP peers can reach connected on the same socket while the map request is pending",
		Connect(Runtime, A, Address) && Connect(Runtime, B, Address) && Until(5000, [&] {
			return Listener.Poll() && Worker.PollExchange().Status == WorkerExchangeStatus::Pending &&
				Connected(A) && Connected(B) && Listener.Peers().size() == 2;
		})))
	{
		return false;
	}
	const auto Peers = Listener.Peers();
	Passed &= Expect("both transport peers have distinct handles and generations",
		Peers[0].Handle != Peers[1].Handle && Peers[0].Generation != Peers[1].Generation);
	A.Close();
	Passed &= Expect("one peer leaving does not close the listener or remove the other peer",
		Until(2000, [&] { return Listener.Poll() && Listener.Peers().size() == 1 && Connected(B); }));
	Listener.Close();
	Listener.Close();
	Passed &= Expect("shutdown immediately clears the listener and its peers",
		Listener.Peers().empty() && !Listener.Address());
	Passed &= Expect("the closed listener releases the exact bind while the worker is still pending",
		Until(2000, [&] { return Contender.Open(Address); }) &&
		Worker.PollExchange().Status == WorkerExchangeStatus::Pending);
	Worker.RequestStop();
	Passed &= Expect("worker shutdown cancels the outstanding exchange without waiting for its deadline",
		Worker.PollExchange().Status == WorkerExchangeStatus::Failed && Worker.ForceStop(2000).has_value());
	return Passed;
}

bool CheckExternal(const char* Coordinator, const char* Worker, const char* SourceMap, const char* TargetMap, const char* RunTime)
{
	const char* Args[]{Coordinator, "--listen", "127.0.0.1", "0", "--run-for-ms", RunTime, Worker, SourceMap, TargetMap, nullptr};
	const auto Release = [](SDL_Process* Process) {
		int Exit = 0;
		if (!SDL_WaitProcess(Process, false, &Exit))
		{
			(void)SDL_KillProcess(Process, true);
			(void)SDL_WaitProcess(Process, true, &Exit);
		}
		SDL_DestroyProcess(Process);
	};
	const std::unique_ptr<SDL_Process, decltype(Release)> Process(SDL_CreateProcess(Args, true), Release);
	if (!Process)
	{
		return false;
	}
	auto* Output = SDL_GetProcessOutput(Process.get());
	if (!Output)
	{
		return false;
	}
	std::string Log;
	const auto Read = [&] {
		char Buffer[1024];
		const auto Count = SDL_ReadIO(Output, Buffer, sizeof(Buffer));
		if (Count)
		{
			Log.append(Buffer, Count);
			std::fwrite(Buffer, 1, Count, stdout);
		}
	};
	constexpr xr_string_view Ready = "COOP-003 coordinator phase=ready port=";
	u16 Port = 0;
	(void)Until(10000, [&] {
		Read();
		if (Log.find("phase=listener-missing") != std::string::npos)
		{
			return true;
		}
		const auto Start = Log.find(Ready);
		if (Start == std::string::npos)
		{
			int Exit = 0;
			return SDL_WaitProcess(Process.get(), false, &Exit);
		}
		const auto Number = Start + Ready.size();
		const auto End = Log.find_first_not_of("0123456789", Number);
		const auto LineEnd = Log.find('\n', Number);
		if (End == std::string::npos || LineEnd == std::string::npos)
		{
			return false;
		}
		const auto WorkerCount = xr_string_view(Log).substr(End, LineEnd - End);
		return (WorkerCount == " workers=2" || WorkerCount == " workers=2\r") &&
			std::from_chars(Log.data() + Number, Log.data() + End, Port).ec == std::errc{};
	});
	if (!Expect("the standalone coordinator publishes the bound UDP port", Port != 0))
	{
		return false;
	}
	LanRuntime Runtime;
	Client A, B;
	SteamNetworkingIPAddr Address{};
	Address.SetIPv4(0x7f000001, Port);
	if (!Connect(Runtime, A, Address) || !Connect(Runtime, B, Address) ||
		!Until(5000, [&] { return Connected(A) && Connected(B); }))
	{
		return false;
	}
	std::puts("COOP-003 coordinator GNS peers connected=2");
	A.Close();
	B.Close();
	int Exit = 0;
	const bool Stopped = Until(80000, [&] {
		Read();
		return SDL_WaitProcess(Process.get(), false, &Exit);
	});
	Read();
	return Expect("the standalone coordinator stops its workers and listener",
		Stopped && Exit == 0 && Log.find("COOP-003 coordinator phase=stopped") != std::string::npos);
}
}

int main(int Count, char** Args)
{
	if (Count == 2 && std::strcmp(Args[1], "--silent-worker") == 0)
	{
		SDL_Delay(30000);
		return 0;
	}
	if (Count > 1 && std::strcmp(Args[1], "-coop_worker_ipc") == 0)
	{
		if (Count != 9 || std::strcmp(Args[3], "1") != 0 || std::strcmp(Args[5], "-overlaypath") != 0 ||
			(std::strcmp(Args[8], "server(fixture_source/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)") != 0 &&
			std::strcmp(Args[8], "server(fixture_target/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)") != 0))
		{
			return 1;
		}
		return std::getchar() == EOF ? 0 : 1;
	}
	if (!SDL_Init(0))
	{
		return 1;
	}
	const struct SdlGuard { ~SdlGuard() { SDL_Quit(); } } Sdl;
	if (Count == 6 && std::strcmp(Args[1], "--native") == 0)
	{
		return CheckExternal(Args[2], Args[3], Args[4], Args[5], "60000") ? 0 : 1;
	}
	if (Count == 3 && std::strcmp(Args[1], "--fixture-coordinator") == 0)
	{
		return CheckExternal(Args[2], Args[0], "fixture_source", "fixture_target", "5000") ? 0 : 1;
	}
	if (Count != 1 || !CheckListener(Args[0]))
	{
		return 1;
	}
	std::puts("Co-op coordinator listener checks passed");
	return 0;
}
