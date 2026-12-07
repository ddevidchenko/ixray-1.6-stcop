#include "CoopLanListener.h"
#include "CoopLanAdmission.h"
#include "CoopMapReplication.h"
#include "CoopPortalRoutes.h"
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

enum class CheckpointFault { None, BeforeCommit, AfterCommit };

struct Options
{
	SteamNetworkingIPAddr Address{};
	u32 RunTimeMs = 0;
	const char* Engine = nullptr;
	Wire::CompatibilityId Content{};
	xr_string_view MapVersion;
	std::vector<std::string> Maps;
	PortalRoutes Routes;
	CheckpointFault Fault = CheckpointFault::None;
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
	if (Index < Count && xr_string_view(Args[Index]) == "--content-id")
	{
		const auto Content = Index + 3 < Count ? Wire::ParseCompatibilityId(Args[Index + 1]) : std::nullopt;
		if (!Content)
		{
			std::fputs("--content-id requires a nonzero 64-digit hexadecimal digest.\n", stderr);
			return {};
		}
		Settings.Content = *Content;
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
	if (Index < Count && xr_string_view(Args[Index]) == "--checkpoint-rollback")
	{
		Settings.Fault = CheckpointFault::BeforeCommit;
		++Index;
	}
	else if (Index < Count && xr_string_view(Args[Index]) == "--checkpoint-recovery")
	{
		Settings.Fault = CheckpointFault::AfterCommit;
		++Index;
	}
	std::vector<xr_string_view> PortalSpecifications;
	while (Index < Count && xr_string_view(Args[Index]) == "--portal")
	{
		if (Index + 3 >= Count || Settings.MapVersion.empty())
		{
			return {};
		}
		PortalSpecifications.emplace_back(Args[Index + 1]);
		Index += 2;
	}
	if (Index >= Count)
	{
		return {};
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
	if (Settings.Fault != CheckpointFault::None && (Settings.Address.GetIPv4() != LoopbackIPv4 || !Settings.RunTimeMs ||
		Settings.MapVersion.empty() || Settings.Maps.size() != 2 || PortalSpecifications.empty()))
	{
		return {};
	}
	for (const auto Specification : PortalSpecifications)
	{
		if (!Settings.Routes.Add(Specification, Settings.Maps))
		{
			std::fprintf(stderr, "Invalid or duplicate co-op portal route %.*s\n", static_cast<int>(Specification.size()), Specification.data());
			return {};
		}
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
	std::optional<MapGameplayReply> PortalCapture;
	u64 NextCapture = 0;
	u32 LastRequest = 0;
	bool Failed = false;
	bool ExitConfirmed = false;
	bool TerminationRequested = false;
	bool CanReplace = true;
	u64 FailedAt = 0;
};

void LogMapGameplayIpcTiming(const WorkerIpcPump& Worker) noexcept
{
	const auto Identity = Worker.Identity();
	const auto Timing = Worker.MapGameplayTiming();
	std::printf("COOP-003 coordinator phase=map-ipc map=%u incarnation=%llu samples=%llu total_ns=%llu max_ns=%llu\n",
		Identity.Map, static_cast<unsigned long long>(Identity.Incarnation), static_cast<unsigned long long>(Timing.Samples),
		static_cast<unsigned long long>(Timing.TotalNs), static_cast<unsigned long long>(Timing.MaxNs));
}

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
		RunPrefix = "coop-native-coordinator-" + std::to_string(World.ServerSession) + "-";
		const auto Journal = fs::path("coop-survivors-" + std::to_string(World.ServerSession));
		std::error_code Error;
		const bool JournalReady = fs::create_directory(Journal, Error);
		if (Snapshot && JournalReady && StartWorkers(Settings))
		{
			Admissions.emplace(World, Workers.front()->Pipe.Identity(), std::move(*Snapshot), Journal, Settings.Content);
			const auto Port = Listener.Address()->m_port;
			std::printf("COOP-003 coordinator phase=ready port=%u workers=%zu\n", static_cast<unsigned>(Port), Workers.size());
			std::fflush(stdout);
			Fault = Settings.Fault;
			Result = Pump(Settings);
		}
		if (!JournalReady)
		{
			std::fprintf(stderr, "Could not create survivor journal directory %s\n", Journal.string().c_str());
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
			LogMapGameplayIpcTiming(Worker->Pipe);
			if (!Exit || (*Exit != 0 && !Worker->Failed))
			{
				std::fprintf(stderr, "COOP-003 coordinator phase=worker-stop-failed map=%u\n", Worker->Pipe.Identity().Map);
				Stopped = false;
			}
		}
		Workers.clear();
		std::puts(Stopped ? "COOP-003 coordinator phase=stopped" : "COOP-003 coordinator phase=stop-failed");
		return Stopped && !HadWorkerFailure ? Result : 1;
	}

private:
	std::unique_ptr<CoordinatorMap> StartWorker(const Options& Settings, MapWorker Identity)
	{
		const auto& Map = Settings.Maps[Identity.Map];
		auto Overlay = RunPrefix + std::to_string(Identity.Map);
		if (Identity.Incarnation != 1)
		{
			Overlay += "-" + std::to_string(Identity.Incarnation);
		}
		std::error_code Error;
		if (!fs::create_directory(Overlay, Error))
		{
			std::fprintf(stderr, "Could not create worker overlay %s\n", Overlay.c_str());
			return {};
		}
		const NativeWorkerLaunch Launch(Settings.Engine, Identity, Map, Overlay.c_str());
		auto Worker = std::make_unique<CoordinatorMap>(World, Identity, Launch.Get(), Map, Settings.MapVersion);
		if (!Worker->Pipe.IsOpen())
		{
			std::fprintf(stderr, "Could not start worker for %s. %s\n", Map.c_str(), SDL_GetError());
			return {};
		}
		std::printf("COOP-003 coordinator phase=worker-started map=%u incarnation=%llu pid=%llu\n",
			Identity.Map, static_cast<unsigned long long>(Identity.Incarnation), static_cast<unsigned long long>(Worker->Pipe.Pid()));
		std::fflush(stdout);
		return Worker;
	}

	bool StartWorkers(const Options& Settings)
	{
		for (std::size_t Index = 0; Index < Settings.Maps.size(); ++Index)
		{
			auto Worker = StartWorker(Settings, {static_cast<u32>(Index), 1});
			if (!Worker)
			{
				return false;
			}
			Workers.push_back(std::move(Worker));
		}
		return true;
	}

	CoordinatorMap* FindWorker(MapWorker Worker) noexcept
	{
		if (Worker.Map < Workers.size())
		{
			auto& Map = Workers[Worker.Map];
			if (!Map->Failed && Map->Pipe.Identity() == Worker)
			{
				return Map.get();
			}
		}
		return nullptr;
	}

	static void Dispatch(void* Context, const TransportEvent& Event) noexcept
	{
		auto& Host = *static_cast<Coordinator*>(Context);
		if (Event.Kind == TransportEventKind::Disconnected)
		{
			for (const auto& Worker : Host.Workers)
			{
				if (Worker->Replication)
				{
					Worker->Replication->Disconnect(Event.Peer);
				}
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
		if (!Envelope)
		{
			return;
		}
		if (Envelope->Header.Type == Wire::MessageType::ClientHello)
		{
			Host.Reply(Host.Admissions->Receive(Event.Peer, Packet));
			return;
		}
		if (const auto Identity = Host.Admissions->WorkerFor(Event.Peer))
		{
			if (auto* Map = Host.FindWorker(*Identity); Map && Map->Replication)
			{
				Map->Replication->Receive(Event.Peer, Packet, SDL_GetTicks());
			}
		}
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
			auto* Map = FindWorker(Grant->Lease.Worker);
			if (!Map)
			{
				return;
			}
			if (Map->Replication)
			{
				const auto Body = Admissions->BodyFor(Response->Peer);
				if (!Body || !Map->Replication->Admit(Response->Peer, *Grant, *Body, SDL_GetTicks()))
				{
					Map->Replication->Disconnect(Response->Peer);
					ClosePeer(Response->Peer);
					return;
				}
				std::printf("COOP-003 coordinator phase=assigned peer=%u transport=%llu profile=%llu life=%u map=%u incarnation=%llu lease=%llu epoch=%u\n",
					Response->Peer.Handle, static_cast<unsigned long long>(Response->Peer.Generation),
					static_cast<unsigned long long>(Grant->Survivor.Profile), Grant->Survivor.Life, Grant->Lease.Worker.Map,
					static_cast<unsigned long long>(Grant->Lease.Worker.Incarnation),
					static_cast<unsigned long long>(Grant->Lease.Generation), Grant->ConnectionEpoch);
				std::fflush(stdout);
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
		Map.FailedAt = SDL_GetTicks();
		HadWorkerFailure = true;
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
		xr_array<TransportPeer, MaxLanSurvivors> Peers;
		const auto Count = Admissions->DisableWorker(Identity, Peers);
		for (const auto& Peer : xr_span(Peers).first(Count))
		{
			Listener.Disconnect(Peer);
		}
		if (ExitCode)
		{
			ConfirmExit(Map);
		}
	}

	void ConfirmExit(CoordinatorMap& Map) noexcept
	{
		Map.ExitConfirmed = true;
		const auto Identity = Map.Pipe.Identity();
		Admissions->WorkerStopped(Identity);
		std::printf("COOP-003 coordinator phase=worker-stop-confirmed map=%u incarnation=%llu\n",
			Identity.Map, static_cast<unsigned long long>(Identity.Incarnation));
		std::fflush(stdout);
	}

	void PollQuarantinedWorker(CoordinatorMap& Map, u64 Now) noexcept
	{
		if (Map.ExitConfirmed)
		{
			return;
		}
		if (Map.Pipe.PollExit())
		{
			ConfirmExit(Map);
			return;
		}
		constexpr u64 StopGraceMs = 5000;
		if (!Map.TerminationRequested && Now >= Map.FailedAt && Now - Map.FailedAt >= StopGraceMs)
		{
			Map.TerminationRequested = true;
			if (Map.Pipe.Terminate())
			{
				ConfirmExit(Map);
			}
		}
	}

	void CloseUnassignablePeers(std::optional<MapWorker> Unavailable = {}) noexcept
	{
		xr_array<TransportPeer, MaxLanSurvivors> Peers;
		const auto Count = Admissions->UnassignablePeers(Peers, Unavailable);
		for (const auto& Peer : xr_span(Peers).first(Count))
		{
			ClosePeer(Peer);
		}
	}

	void ReplaceWorker(const Options& Settings, std::unique_ptr<CoordinatorMap>& Map)
	{
		const auto Previous = Map->Pipe.Identity();
		if (!Map->ExitConfirmed || !Admissions->NeedsReplacement(Previous))
		{
			return;
		}
		if (Map->CanReplace && Previous.Incarnation != u64(-1))
		{
			Map->CanReplace = false;
			const MapWorker Next{Previous.Map, Previous.Incarnation + 1};
			if (auto Replacement = StartWorker(Settings, Next))
			{
				// A replacement must acknowledge a restored life before another automatic restart.
				Replacement->CanReplace = false;
				LogMapGameplayIpcTiming(Map->Pipe);
				Map = std::move(Replacement);
				Admissions->WorkerReplaced(Next);
				std::printf("COOP-003 coordinator phase=worker-replaced map=%u incarnation=%llu\n",
					Next.Map, static_cast<unsigned long long>(Next.Incarnation));
				std::fflush(stdout);
				return;
			}
		}
		CloseUnassignablePeers(Previous);
	}

	void FailCheckpointWorker(CoordinatorMap& Map)
	{
		Fault = CheckpointFault::None;
		DisableWorker(Map);
		if (Map.Pipe.Terminate())
		{
			ConfirmExit(Map);
		}
	}

	void InjectCheckpointRollback(const WorkerCommand& Fence)
	{
		const auto Destination = Admissions->PendingDestination(Fence.Subject, Fence.Lease);
		auto* Target = Destination ? FindWorker(*Destination) : nullptr;
		if (!Target)
		{
			return;
		}
		std::printf("COOP-003 coordinator phase=checkpoint-pre-commit profile=%llu life=%u source=%u incarnation=%llu lease=%llu destination=%u destination_incarnation=%llu\n",
			static_cast<unsigned long long>(Fence.Subject.Profile), Fence.Subject.Life,
			Fence.Lease.Worker.Map, static_cast<unsigned long long>(Fence.Lease.Worker.Incarnation),
			static_cast<unsigned long long>(Fence.Lease.Generation), Destination->Map, static_cast<unsigned long long>(Destination->Incarnation));
		FailCheckpointWorker(*Target);
	}

	bool ApplyUpdate(CoordinatorMap& Map, WorkerIpcUpdate& Update, u64 Now)
	{
		if (const auto* Exchange = std::get_if<WorkerExchange>(&Update))
		{
			const auto& ReplyCommand = Exchange->Reply.Command;
			const auto& Body = Exchange->Reply.Body;
			if (Fault == CheckpointFault::AfterCommit && Exchange->Reply.Accepted && Body && Body->IsAssigned() &&
				Body->LifeId == ReplyCommand.Subject.Life && Admissions->IsCommittedActivation(ReplyCommand))
			{
				// The worker restored the actor. Discard its receipt to exercise recovery before publication.
				std::printf("COOP-003 coordinator phase=checkpoint-post-commit profile=%llu life=%u destination=%u incarnation=%llu lease=%llu arrival=%u\n",
					static_cast<unsigned long long>(ReplyCommand.Subject.Profile), ReplyCommand.Subject.Life,
					ReplyCommand.Lease.Worker.Map, static_cast<unsigned long long>(ReplyCommand.Lease.Worker.Incarnation),
					static_cast<unsigned long long>(ReplyCommand.Lease.Generation), ReplyCommand.Arrival);
				FailCheckpointWorker(Map);
				return true;
			}
			const auto Traveller = ReplyCommand.Operation == WorkerOperation::Fence && Exchange->Reply.Accepted
				? Admissions->PeerFor(ReplyCommand.Subject, ReplyCommand.Lease) : std::nullopt;
			const auto Response = Admissions->CompleteWorkerCommand(Map.Pipe.Identity(), *Exchange);
			if (!Response)
			{
				return false;
			}
			if (Exchange->Reply.Command.Operation == WorkerOperation::Activate && Exchange->Reply.Accepted)
			{
				Map.CanReplace = true;
			}
			if (Traveller && Map.Replication)
			{
				// Retire the source scope. The next capture publishes the departure to the remaining peers.
				Map.Replication->Disconnect(*Traveller);
			}
			if (Fault == CheckpointFault::BeforeCommit && ReplyCommand.Operation == WorkerOperation::Fence && Exchange->Reply.Accepted)
			{
				InjectCheckpointRollback(ReplyCommand);
			}
			Reply(*Response);
			return true;
		}
		if (!Map.Replication)
		{
			return false;
		}
		if (auto* Gameplay = std::get_if<GameplayReply>(&Update))
		{
			if (Gameplay->Address.Operation == GameplayOperation::ReadInventory)
			{
				Map.Replication->CompleteOwnerInventory(std::move(*Gameplay));
			}
			else
			{
				Map.Replication->CompleteInputBind(*Gameplay);
			}
			return true;
		}
		auto* Capture = std::get_if<MapGameplayReply>(&Update);
		Map.NextCapture = Now + 16;
		if (!Capture || !Map.Replication->Publish(*Capture, Now))
		{
			return false;
		}
		bool HasEligiblePortal = false;
		for (auto& Sample : xr_span(Capture->Capture->Roster).first(Capture->Capture->Count))
		{
			if (Sample.Portal && !Map.Replication->CanTravel(Sample.Actor))
			{
				Sample.Portal.reset();
			}
			HasEligiblePortal |= Sample.Portal.has_value();
		}
		if (HasEligiblePortal)
		{
			Map.PortalCapture = std::move(*Capture);
		}
		return true;
	}

	bool BeginWorkerRequest(CoordinatorMap& Map, u64 Now)
	{
		if (const auto Request = Admissions->BeginWorkerCommand(Map.Pipe.Identity()))
		{
			constexpr u32 TransferTimeoutMs = 90000;
			return Map.Pipe.BeginExchange(Request->Command, TransferTimeoutMs, Request->Snapshot);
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
			xr_array<MapActionInput, MaxMapActions> Actions;
			xr_array<MapActionReceipt, MaxWorkerSurvivors> Receipts;
			const auto Count = Map.Replication->TakeInputs(Inputs);
			const MapActionBatch Batch{xr_span(Actions).first(Map.Replication->TakeActions(Actions)),
				xr_span(Receipts).first(Map.Replication->ActionReceipts(Receipts))};
			Map.LastRequest = Request;
			return Map.Pipe.BeginMapGameplay({World, Map.Pipe.Identity(), Request}, xr_span(Inputs).first(Count), GameplayTimeoutMs, Batch);
		}
		if (const auto Inventory = Map.Replication->BeginOwnerInventory(Request, Now))
		{
			Map.LastRequest = Request;
			return Map.Pipe.BeginGameplay(*Inventory, GameplayTimeoutMs);
		}
		return true;
	}

	void PollWorker(CoordinatorMap& Map, u64 Now)
	{
		if (Map.Failed)
		{
			PollQuarantinedWorker(Map, Now);
			return;
		}
		if (auto Update = Map.Pipe.Poll())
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
	}

	void ScheduleWorker(CoordinatorMap& Map, u64 Now)
	{
		if (Map.Failed)
		{
			return;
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

	int Pump(const Options& Settings)
	{
		const auto Started = SDL_GetTicks();
		std::vector<MapWorker> Available;
		Available.reserve(Workers.size());
		while (!g_StopRequested && (!Settings.RunTimeMs || SDL_GetTicks() - Started < Settings.RunTimeMs))
		{
			if (!Listener.Poll(Dispatch, this))
			{
				std::puts("COOP-003 coordinator phase=listener-failed");
				return 1;
			}
			const auto Now = SDL_GetTicks();
			// Collect failures from every worker before moving the durable ownership boundary.
			Available.clear();
			for (const auto& Worker : Workers)
			{
				PollWorker(*Worker, Now);
			}
			for (const auto& Worker : Workers)
			{
				if (!Worker->Failed)
				{
					Available.push_back(Worker->Pipe.Identity());
				}
			}
			for (auto& Worker : Workers)
			{
				if (Worker->PortalCapture)
				{
					(void)Settings.Routes.Dispatch(*Worker->PortalCapture, Available, *Admissions);
					Worker->PortalCapture.reset();
				}
			}
			Admissions->CommitReadyTransfers(Available);
			bool CanProgress = false;
			for (auto& Worker : Workers)
			{
				ReplaceWorker(Settings, Worker);
				ScheduleWorker(*Worker, Now);
				CanProgress |= !Worker->Failed || !Worker->ExitConfirmed;
			}
			CloseUnassignablePeers();
			if (!CanProgress)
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
	std::string RunPrefix;
	bool HadWorkerFailure = false;
	CheckpointFault Fault = CheckpointFault::None;
};
}

int main(int Count, char** Args)
{
	const auto Settings = ParseOptions(Count, Args);
	if (!Settings)
	{
		std::fputs("Usage: CoopCoordinator --listen <IPv4 address> <UDP port> [--run-for-ms <milliseconds>] [--content-id <digest>] [--map-version <version>] [--checkpoint-rollback | --checkpoint-recovery] [--portal <source:name:destination:arrival>]... <xrServerCLI> <map> [map...]\n", stderr);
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
