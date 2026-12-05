#include "CoopLanListener.h"
#include "CoopLanAdmission.h"
#include "CoopNativeWorkerLaunch.h"
#include "CoopWorkerProcess.h"
#include "LoopbackListener.h"
#include "WorkerSurvivorSnapshot.h"

#include <SDL3/SDL_init.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_timer.h>
#include <steam/isteamnetworkingutils.h>

#include <algorithm>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;
namespace fs = std::filesystem;

struct Options
{
	SteamNetworkingIPAddr Address{};
	u32 RunTimeMs = 0;
	const char* Engine = nullptr;
	std::vector<std::string> Maps;
};

volatile std::sig_atomic_t g_StopRequested = 0;

void RequestStop(int)
{
	g_StopRequested = 1;
}

template <class Integer>
bool ParseNumber(xr_string_view Text, Integer& Value)
{
	const auto Result = std::from_chars(Text.data(), Text.data() + Text.size(), Value);
	return Result.ec == std::errc{} && Result.ptr == Text.data() + Text.size();
}

std::optional<Options> ParseOptions(int Count, char** Args)
{
	Options Settings;
	u16 Port = 0;
	if (Count < 6 || xr_string_view(Args[1]) != "--listen" || !Settings.Address.ParseString(Args[2]) ||
		!Settings.Address.IsIPv4() || Settings.Address.m_port || !ParseNumber(Args[3], Port) ||
		(!Port && Settings.Address.GetIPv4() != LoopbackIPv4))
	{
		return {};
	}
	Settings.Address.m_port = Port;
	int Index = 4;
	if (xr_string_view(Args[Index]) == "--run-for-ms")
	{
		if (Count < 8 || !ParseNumber(Args[Index + 1], Settings.RunTimeMs) || !Settings.RunTimeMs)
		{
			return {};
		}
		Index += 2;
	}
	Settings.Engine = Args[Index++];
	for (; Index < Count; ++Index)
	{
		const xr_string_view Map = Args[Index];
		if (Map.empty() || Map.size() > 63 || Map.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != Map.npos ||
			std::ranges::find(Settings.Maps, Map) != Settings.Maps.end())
		{
			return {};
		}
		Settings.Maps.emplace_back(Map);
	}
	return Settings;
}

class Coordinator
{
public:
	int Run(const Options& Settings)
	{
		if (!Listener.Open(Settings.Address))
		{
			std::puts("COOP-003 coordinator phase=listener-failed");
			return 1;
		}
		int Result = 1;
		auto Snapshot = EncodeSurvivorSnapshot({});
		if (Snapshot && StartWorkers(Settings))
		{
			const WorldIdentity World{std::max<u64>(1, SDL_GetPerformanceCounter()), 1};
			Admissions.emplace(World, Workers.front()->Identity(), std::move(*Snapshot));
			const auto Port = Listener.Address()->m_port;
			std::printf("COOP-003 coordinator phase=ready port=%u workers=%zu\n", static_cast<unsigned>(Port), Workers.size());
			std::fflush(stdout);
			Result = Pump(Settings.RunTimeMs);
		}
		Listener.Close();
		for (const auto& Worker : Workers)
		{
			Worker->RequestStop();
		}
		bool Stopped = true;
		for (const auto& Worker : Workers)
		{
			const auto Exit = Worker->Stop();
			if (!Exit || *Exit != 0)
			{
				std::fprintf(stderr, "COOP-003 coordinator phase=worker-stop-failed map=%u\n", Worker->Identity().Map);
				Stopped = false;
			}
		}
		Workers.clear();
		std::puts(Stopped ? "COOP-003 coordinator phase=stopped" : "COOP-003 coordinator phase=stop-failed");
		return Stopped ? Result : 1;
	}

private:
	bool StartWorkers(const Options& Settings)
	{
		const auto Prefix = "coop-native-coordinator-" + std::to_string(SDL_GetPerformanceCounter()) + "-";
		for (const auto& Map : Settings.Maps)
		{
			const MapWorker Identity{static_cast<u32>(Workers.size()), 1};
			const auto Overlay = Prefix + std::to_string(Identity.Map);
			std::error_code Error;
			if (!fs::create_directory(Overlay, Error))
			{
				std::fprintf(stderr, "Could not create worker overlay %s\n", Overlay.c_str());
				return false;
			}
			const NativeWorkerLaunch Launch(Settings.Engine, Identity, Map, Overlay.c_str());
			auto Worker = std::make_unique<WorkerProcess>(Identity, Launch.Get(), 5000);
			if (!Worker->IsOpen())
			{
				std::fprintf(stderr, "Could not start worker for %s. %s\n", Map.c_str(), SDL_GetError());
				return false;
			}
			Workers.push_back(std::move(Worker));
		}
		return true;
	}

	static void Dispatch(void* Context, const TransportEvent& Event) noexcept
	{
		auto& Host = *static_cast<Coordinator*>(Context);
		if (Event.Kind == TransportEventKind::Disconnected)
		{
			Host.Admissions->Disconnect(Event.Peer);
		}
		else if (Event.Kind == TransportEventKind::Packet)
		{
			Host.Reply(Host.Admissions->Receive(Event.Peer, Event.GetPayload()));
		}
	}

	void Reply(const std::optional<LanReply>& Response) noexcept
	{
		if (!Response)
		{
			return;
		}
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		std::size_t Length = 0;
		if (const auto* Grant = std::get_if<LanGrant>(&Response->Message))
		{
			Length = EncodeLanGrant(*Grant, Bytes).value_or(0);
		}
		else
		{
			Length = Wire::EncodeAdmissionReject(std::get<Wire::AdmissionReject>(Response->Message), Bytes).value_or(0);
		}
		if (Length)
		{
			// A peer can retry under backpressure. Its reservation and acknowledged life remain idempotent.
			(void)Listener.Send(Response->Peer, xr_span(Bytes).first(Length));
		}
	}

	bool PumpAdmissions(WorkerProcess& Worker)
	{
		if (Admissions->AwaitingWorker())
		{
			const auto Exchange = Worker.PollExchange();
			if (Exchange.Status == WorkerExchangeStatus::Pending)
			{
				return true;
			}
			if (!Exchange.Result)
			{
				return false;
			}
			const auto Response = Admissions->CompleteActivation(Worker.Identity(), *Exchange.Result);
			if (!Response)
			{
				return false;
			}
			Reply(*Response);
		}
		const auto Command = Admissions->BeginActivation();
		constexpr u32 ActivationTimeoutMs = 90000;
		return !Command || Worker.BeginExchange(*Command, ActivationTimeoutMs, Admissions->ActivationSnapshot());
	}

	int Pump(u32 RunTimeMs)
	{
		const auto Started = SDL_GetTicks();
		while (!g_StopRequested && (!RunTimeMs || SDL_GetTicks() - Started < RunTimeMs))
		{
			if (!Listener.Poll(Dispatch, this))
			{
				std::puts("COOP-003 coordinator phase=listener-failed");
				return 1;
			}
			for (const auto& Worker : Workers)
			{
				if (const auto Exit = Worker->PollExit())
				{
					std::fprintf(stderr, "COOP-003 coordinator phase=worker-exited map=%u exit=%d\n", Worker->Identity().Map, *Exit);
					return 1;
				}
			}
			if (!PumpAdmissions(*Workers.front()))
			{
				std::puts("COOP-003 coordinator phase=activation-failed");
				return 1;
			}
			SDL_Delay(1);
		}
		return 0;
	}

	std::vector<std::unique_ptr<WorkerProcess>> Workers;
	LanRuntime Runtime;
	LanListener Listener{Runtime};
	std::optional<LanAdmissions> Admissions;
};
}

int main(int Count, char** Args)
{
	const auto Settings = ParseOptions(Count, Args);
	if (!Settings)
	{
		std::fputs("Usage: CoopCoordinator --listen <IPv4 address> <UDP port> [--run-for-ms <milliseconds>] <xrServerCLI> <map> [map...]\n", stderr);
		return 1;
	}
	if (!SDL_Init(0))
	{
		std::fprintf(stderr, "%s\n", SDL_GetError());
		return 1;
	}
	const struct SdlGuard { ~SdlGuard() { SDL_Quit(); } } Sdl;
	std::signal(SIGINT, RequestStop);
	std::signal(SIGTERM, RequestStop);
#ifdef SIGPIPE
	std::signal(SIGPIPE, SIG_IGN);
#endif
	Coordinator Host;
	return Host.Run(*Settings);
}
