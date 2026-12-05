#include "CoopLanListener.h"
#include "CoopLanAdmission.h"
#include "CoopMapReplication.h"
#include "CoopNativeWorkerLaunch.h"
#include "CoopWorkerIpcPump.h"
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
	xr_string_view MapVersion;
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
	if (Index < Count && xr_string_view(Args[Index]) == "--map-version")
	{
		if (Index + 3 >= Count || !IsPlayableMapVersion(Args[Index + 1]))
		{
			return {};
		}
		Settings.MapVersion = Args[Index + 1];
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
	return Settings.Maps.empty() ? std::nullopt : std::optional(std::move(Settings));
}

struct CoordinatorMap
{
	CoordinatorMap(WorldIdentity World, MapWorker Identity, const char* const* Arguments, xr_string_view Map, xr_string_view Version)
		: Pipe(Identity, Arguments, 5000)
	{
		if (!Version.empty())
		{
			Replication.emplace(World, Identity, Map, Version);
		}
	}

	WorkerIpcPump Pipe;
	std::optional<MapReplicationSession> Replication;
	u64 NextCapture = 0;
	u32 LastRequest = 0;
	bool Failed = false;
};

class Coordinator : private IMapReplicationTransport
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
		World = {std::max<u64>(1, SDL_GetPerformanceCounter()), 1};
		if (Snapshot && StartWorkers(Settings))
		{
			Admissions.emplace(World, Workers.front()->Pipe.Identity(), std::move(*Snapshot));
			const auto Port = Listener.Address()->m_port;
			std::printf("COOP-003 coordinator phase=ready port=%u workers=%zu\n", static_cast<unsigned>(Port), Workers.size());
			std::fflush(stdout);
			Result = Pump(Settings.RunTimeMs);
		}
		Listener.Close();
		for (const auto& Worker : Workers)
		{
			Worker->Pipe.RequestStop();
		}
		bool Stopped = true;
		for (const auto& Worker : Workers)
		{
			const auto Exit = Worker->Pipe.Stop();
			if (!Exit || (*Exit != 0 && !Worker->Failed))
			{
				std::fprintf(stderr, "COOP-003 coordinator phase=worker-stop-failed map=%u\n", Worker->Pipe.Identity().Map);
				Stopped = false;
			}
			if (Worker->Failed)
			{
				Result = 1;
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
			auto Worker = std::make_unique<CoordinatorMap>(World, Identity, Launch.Get(), Map, Settings.MapVersion);
			if (!Worker->Pipe.IsOpen())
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
		auto& Replication = Host.Workers.front()->Replication;
		if (Event.Kind == TransportEventKind::Disconnected)
		{
			if (Replication)
			{
				Replication->Disconnect(Event.Peer);
			}
			Host.Admissions->Disconnect(Event.Peer);
			return;
		}
		if (Event.Kind != TransportEventKind::Packet)
		{
			return;
		}
		const auto Packet = Event.GetPayload();
		const auto Envelope = Wire::DecodeEnvelope(Packet);
		if (Replication && Envelope && Envelope->Header.Type != Wire::MessageType::ClientHello)
		{
			Replication->Receive(Event.Peer, Packet, SDL_GetTicks());
			return;
		}
		Host.Reply(Host.Admissions->Receive(Event.Peer, Packet));
	}

	ReliableSendAttempt SendReliable(TransportPeer Peer, xr_span<const u8> Packet) noexcept override
	{
		return Listener.Send(Peer, Packet);
	}

	SnapshotSendAttempt SendSnapshot(TransportPeer Peer, xr_span<const u8> Packet) noexcept override
	{
		return Listener.SendSnapshot(Peer, Packet);
	}

	void ClosePeer(TransportPeer Peer) noexcept override
	{
		Admissions->Disconnect(Peer);
		Listener.Disconnect(Peer);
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
			// Initial admissions still originate on the first configured map.
			if (auto& Replication = Workers.front()->Replication)
			{
				const auto Body = Admissions->BodyFor(Response->Peer);
				if (!Body || !Replication->Admit(Response->Peer, *Grant, *Body, SDL_GetTicks()))
				{
					Replication->Disconnect(Response->Peer);
					ClosePeer(Response->Peer);
				}
				return;
			}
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

	void DisableWorker(CoordinatorMap& Map, std::optional<int> ExitCode = {}) noexcept
	{
		Map.Failed = true;
		Map.Pipe.RequestStop();
		const auto Identity = Map.Pipe.Identity();
		if (ExitCode)
		{
			std::printf("COOP-003 coordinator phase=worker-exited map=%u exit=%d incarnation=%llu\n",
				Identity.Map, *ExitCode, static_cast<unsigned long long>(Identity.Incarnation));
		}
		else
		{
			std::printf("COOP-003 coordinator phase=worker-exchange-failed map=%u incarnation=%llu\n",
				Identity.Map, static_cast<unsigned long long>(Identity.Incarnation));
		}
		std::fflush(stdout);
		if (Map.Replication)
		{
			Map.Replication->ClosePeers(*this);
			Map.Replication.reset();
		}
		if (&Map == Workers.front().get())
		{
			xr_array<TransportPeer, MaxLanSurvivors> Peers;
			const auto Count = Admissions->DisableInitialMap(Peers);
			for (const auto& Peer : xr_span(Peers).first(Count))
			{
				Listener.Disconnect(Peer);
			}
		}
	}

	bool ApplyUpdate(CoordinatorMap& Map, const WorkerIpcUpdate& Update, u64 Now)
	{
		if (const auto* Activation = std::get_if<WorkerExchange>(&Update))
		{
			if (&Map != Workers.front().get())
			{
				return false;
			}
			const auto Response = Admissions->CompleteActivation(Map.Pipe.Identity(), *Activation);
			if (!Response)
			{
				return false;
			}
			Reply(*Response);
			return true;
		}
		if (!Map.Replication)
		{
			return false;
		}
		if (const auto* Bind = std::get_if<GameplayReply>(&Update))
		{
			Map.Replication->CompleteInputBind(*Bind);
			return true;
		}
		const auto* Capture = std::get_if<MapGameplayReply>(&Update);
		Map.NextCapture = Now + 16;
		return Capture && Map.Replication->Publish(*Capture, Now);
	}

	bool BeginWorkerRequest(CoordinatorMap& Map, u64 Now)
	{
		if (&Map == Workers.front().get())
		{
			constexpr u32 ActivationTimeoutMs = 90000;
			if (const auto Command = Admissions->BeginActivation())
			{
				return Map.Pipe.BeginExchange(*Command, ActivationTimeoutMs, Admissions->ActivationSnapshot());
			}
		}
		if (!Map.Replication)
		{
			return true;
		}
		constexpr u32 GameplayTimeoutMs = 5000;
		const u32 Request = Map.LastRequest == u32(-1) ? 1u : Map.LastRequest + 1u;
		if (const auto Bind = Map.Replication->BeginInputBind(Request))
		{
			Map.LastRequest = Request;
			return Map.Pipe.BeginGameplay(*Bind, GameplayTimeoutMs);
		}
		if (Now >= Map.NextCapture && Map.Replication->HasPeers())
		{
			xr_array<MapGameplayInput, MaxWorkerSurvivors> Inputs;
			const auto Count = Map.Replication->TakeInputs(Inputs);
			Map.LastRequest = Request;
			return Map.Pipe.BeginMapGameplay({World, Map.Pipe.Identity(), Request}, xr_span(Inputs).first(Count), GameplayTimeoutMs);
		}
		return true;
	}

	void PumpWorker(CoordinatorMap& Map, u64 Now)
	{
		if (Map.Failed)
		{
			return;
		}
		if (const auto Update = Map.Pipe.Poll())
		{
			if (const auto* Failure = std::get_if<WorkerIpcFailure>(&*Update))
			{
				DisableWorker(Map, Failure->ExitCode);
				return;
			}
			if (!ApplyUpdate(Map, *Update, Now))
			{
				DisableWorker(Map);
				return;
			}
		}
		if (Map.Replication)
		{
			Map.Replication->Pump(*this, Now);
		}
		if (!Map.Pipe.Busy() && !BeginWorkerRequest(Map, Now))
		{
			DisableWorker(Map);
		}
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
			const auto Now = SDL_GetTicks();
			bool AnyAvailable = false;
			for (const auto& Worker : Workers)
			{
				PumpWorker(*Worker, Now);
				AnyAvailable |= !Worker->Failed;
			}
			if (!AnyAvailable)
			{
				return 1;
			}
			SDL_Delay(1);
		}
		return 0;
	}

	std::vector<std::unique_ptr<CoordinatorMap>> Workers;
	LanRuntime Runtime;
	LanListener Listener{Runtime};
	std::optional<LanAdmissions> Admissions;
	WorldIdentity World;
};
}

int main(int Count, char** Args)
{
	const auto Settings = ParseOptions(Count, Args);
	if (!Settings)
	{
		std::fputs("Usage: CoopCoordinator --listen <IPv4 address> <UDP port> [--run-for-ms <milliseconds>] [--map-version <version>] <xrServerCLI> <map> [map...]\n", stderr);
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
