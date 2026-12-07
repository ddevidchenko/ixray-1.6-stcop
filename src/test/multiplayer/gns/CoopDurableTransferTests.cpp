#include "CoopLanAdmission.h"
#include "CoopPortalRoutes.h"
#include "CoopWorkerEndpoint.h"
#include "CoopWorkerIpcPump.h"
#include "WorkerSurvivorSnapshot.h"
#include "../portable/Platform/CoopWorkerStdio.h"

#include <SDL3/SDL_timer.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <utility>

namespace CoopDurableTransferTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;
namespace fs = std::filesystem;

constexpr WorldIdentity World{621, 1};
constexpr MapWorker Source{0, 1}, Target{1, 1}, Replacement{1, 2};
constexpr TransportPeer Traveller{10, 11}, Rejoined{12, 13}, Companion{14, 15};
constexpr u32 Arrival = 2;
constexpr u32 Timeout = 3000;
constexpr int WithheldExit = 7;
constexpr int BeforeCommitExit = 8;
constexpr xr_string_view ExitName = "exit_to_swamps";

SurvivorSnapshot FrozenSurvivor()
{
	SurvivorSnapshot State;
	State.Health = .625f;
	State.Satiety = .375f;
	State.Money = 370;
	State.Pose = SurvivorPose{10.f, 2.f, 7.f, .25f, -.125f, 0.f};
	State.Items.push_back({"bandage", .75f, SurvivorItemPlace::Belt, 0, SurvivorConsumable{2}});
	return State;
}

class Actors final : public IWorkerSurvivors
{
public:
	explicit Actors(MapWorker Identity, bool Lan) : Identity(Identity), Lan(Lan) {}

	bool Restore(const WorkerCommand& Command, xr_span<const u8> Payload) noexcept override
	{
		const auto Index = Command.Subject.Profile - 1;
		const bool ValidArrival = Identity.Map != 0 ? Command.Arrival == Arrival :
			Command.Arrival == 0 || (Lan && Command.Transfer && Command.Arrival == Arrival);
		if (Index >= Bodies.size() || Bodies[Index] || !ValidArrival)
		{
			return false;
		}
		const auto State = DecodeSurvivorSnapshot(Payload);
		if (!State || *State != (Command.Transfer ? FrozenSurvivor() : SurvivorSnapshot{}))
		{
			return false;
		}
		Bodies[Index] = EntityRef{static_cast<u16>(Command.Subject.Profile), static_cast<u32>(Command.Lease.Generation), Command.Subject.Life};
		Positions[Index] = 0.f;
		Satiety[Index] = State->Satiety;
		if (Index == 0)
		{
			Entered = false;
			PortalReported = false;
		}
		return true;
	}

	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand& Command) noexcept override
	{
		const auto Index = Command.Subject.Profile - 1;
		if (!BodyFor(Command))
		{
			return {};
		}
		auto State = FrozenSurvivor();
		State.Satiety = Satiety[Index];
		auto Snapshot = EncodeSurvivorSnapshot(State);
		if (Snapshot)
		{
			Bodies[Index].reset();
		}
		return Snapshot;
	}

	std::optional<EntityRef> BodyFor(const WorkerCommand& Command) noexcept override
	{
		const auto Index = Command.Subject.Profile - 1;
		return Index < Bodies.size() ? Bodies[Index] : std::nullopt;
	}

	bool ApplyGameplay(const GameplayRequest& Request, GameplayReply& Reply) noexcept override
	{
		const auto Index = Request.Address.Subject.Profile - 1;
		switch (Request.Address.Operation)
		{
		case GameplayOperation::BindInput: return true;
		case GameplayOperation::SubmitInput:
			Positions[Index] += Request.Input.Forward;
			Entered |= Index == 0 && Request.Input.Forward > 0;
			return true;
		case GameplayOperation::ReadActor:
			Reply.Snapshot = ActorSnapshot{.Tick = Tick, .Position = {Positions[Index], 0.f, 0.f}, .Alive = true,
				.Conditions = SurvivorConditions{1.f, 0.f, Satiety[Index], 1.f}};
			return true;
		}
		return false;
	}

	std::optional<PortalName> TakePortalEntry(const GameplayAddress& Address) noexcept override
	{
		if ((Lan ? Entered : Identity == Source) && Address.Subject.Profile == 1 && !std::exchange(PortalReported, true))
		{
			if (Identity == Source && Address.Lease.Generation == 1)
			{
				Satiety[0] = FrozenSurvivor().Satiety;
			}
			return PortalName::Parse(Identity == Source ? ExitName : "exit_to_cordon");
		}
		return {};
	}

	std::optional<u32> CompletedGameplayTick() const noexcept override { return Tick; }
	void Advance() noexcept { ++Tick; }

private:
	MapWorker Identity;
	u32 Tick = 1;
	bool PortalReported = false;
	bool Lan;
	bool Entered = false;
	xr_array<std::optional<EntityRef>, 2> Bodies;
	xr_array<f32, 2> Positions{};
	xr_array<f32, 2> Satiety{1.f, 1.f};
};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

template <class Poll>
auto Await(Poll Read)
{
	auto Result = Read();
	const auto Deadline = SDL_GetTicks() + Timeout;
	while (!Result && SDL_GetTicks() < Deadline)
	{
		SDL_Delay(1);
		Result = Read();
	}
	return Result;
}

std::optional<LanReply> Join(LanAdmissions& Host, TransportPeer Peer, LanJoinKey Key)
{
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeClientHello({1, {}, {}, LanAdmissionRules, "Survivor", Key}, Bytes);
	return Size ? Host.Receive(Peer, xr_span(Bytes).first(*Size)) : std::nullopt;
}

std::optional<WorkerExchange> Exchange(LanAdmissions& Host, WorkerIpcPump& Worker, WorkerOperation Operation, bool Accepted = true)
{
	const auto Request = Host.BeginWorkerCommand(Worker.Identity());
	if (!Request || Request->Command.Operation != Operation ||
		!Worker.BeginExchange(Request->Command, Timeout, Request->Snapshot))
	{
		return {};
	}
	auto Update = Await([&] { return Worker.Poll(); });
	if (auto* Reply = Update ? std::get_if<WorkerExchange>(&*Update) : nullptr; Reply && Reply->Reply.Accepted == Accepted)
	{
		return std::move(*Reply);
	}
	return {};
}

bool ReadActor(WorkerIpcPump& Worker, const WorkerReply& Activation, u32 Id, bool Expected)
{
	const auto& Command = Activation.Command;
	const GameplayRequest Read{{Command.Subject, Command.Lease, *Activation.Body, 0, Id, GameplayOperation::ReadActor}};
	if (!Worker.BeginGameplay(Read, Timeout))
	{
		return false;
	}
	const auto Update = Await([&] { return Worker.Poll(); });
	const auto* Reply = Update ? std::get_if<GameplayReply>(&*Update) : nullptr;
	return Reply && Reply->Accepted == Expected && Reply->Snapshot.has_value() == Expected;
}

bool ConfirmExit(LanAdmissions& Host, WorkerIpcPump& Worker, int Code)
{
	xr_array<TransportPeer, MaxLanSurvivors> Peers;
	(void)Host.DisableWorker(Worker.Identity(), Peers);
	const auto ExitCode = Await([&] { return Worker.PollExit(); });
	if (ExitCode != Code)
	{
		return false;
	}
	Host.WorkerStopped(Worker.Identity());
	return true;
}

bool CheckTransfer(const char* Executable, const fs::path& JournalDirectory, bool AfterCommit)
{
	const char* SourceArgs[]{Executable, "--transfer-test-child", "source", nullptr};
	const char* TargetArgs[]{Executable, "--transfer-test-child", AfterCommit ? "withhold" : "destination", nullptr};
	const char* ReplacementArgs[]{Executable, "--transfer-test-child", "replacement", nullptr};
	WorkerIpcPump SourcePipe(Source, SourceArgs), TargetPipe(Target, TargetArgs);
	const auto Initial = EncodeSurvivorSnapshot({});
	if (!SourcePipe.IsOpen() || !TargetPipe.IsOpen() || !Initial)
	{
		return false;
	}
	LanAdmissions Host(World, Source, *Initial, JournalDirectory);
	(void)Join(Host, Traveller, {1});
	(void)Join(Host, Companion, {2});
	const auto Moving = Exchange(Host, SourcePipe, WorkerOperation::Activate);
	const auto Joined = Moving ? Host.CompleteWorkerCommand(Source, *Moving) : std::nullopt;
	const auto* FirstGrant = Joined && *Joined ? std::get_if<LanGrant>(&(**Joined).Message) : nullptr;
	if (!Moving || !Moving->Reply.Body || !FirstGrant)
	{
		return false;
	}
	const auto Staying = Exchange(Host, SourcePipe, WorkerOperation::Activate);
	if (!Staying || !Staying->Reply.Body || !Host.CompleteWorkerCommand(Source, *Staying))
	{
		return false;
	}
	const auto Subject = Moving->Reply.Command.Subject;
	const auto Original = Moving->Reply.Command.Lease;
	const auto File = JournalDirectory / "1-1.ctj";
	const std::vector<std::string> Maps{"mp_cordon", "mp_swamps"};
	PortalRoutes Routes;
	if (!Expect("only unique configured source exits can target another installed map and a nonzero arrival",
		!Routes.Add("mp_cordon:exit_to_swamps:missing:2", Maps) && !Routes.Add("mp_cordon:exit_to_swamps:mp_cordon:2", Maps) &&
		!Routes.Add("mp_cordon:exit_to_swamps:mp_swamps:0", Maps) && !Routes.Add("mp_cordon:../exit:mp_swamps:2", Maps) &&
		Routes.Add("mp_cordon:exit_to_swamps:mp_swamps:2", Maps) && !Routes.Add("mp_cordon:exit_to_swamps:mp_swamps:3", Maps)))
	{
		return false;
	}
	const xr_array Available{Source, Target};
	if (!SourcePipe.BeginMapGameplay({World, Source, 1}, {}, Timeout))
	{
		return false;
	}
	const auto Report = Await([&] { return SourcePipe.Poll(); });
	const auto* Capture = Report ? std::get_if<MapGameplayReply>(&*Report) : nullptr;
	if (!Expect("the source IPC lane reports the authored exit only for the traveller",
		Capture && Capture->Capture && Capture->Capture->Count == 2 &&
		Capture->Capture->Roster[0].Portal == PortalName::Parse(ExitName) && !Capture->Capture->Roster[1].Portal))
	{
		return false;
	}
	PortalRoutes InvalidArrival;
	if (!InvalidArrival.Add("mp_cordon:exit_to_swamps:mp_swamps:3", Maps) ||
		InvalidArrival.Dispatch(*Capture, Available, Host) != 1)
	{
		return false;
	}
	const auto Declined = Exchange(Host, TargetPipe, WorkerOperation::Prepare, false);
	const auto PrepareResult = Declined ? Host.CompleteWorkerCommand(Target, *Declined) : std::nullopt;
	const auto Unchanged = Join(Host, Traveller, {1});
	const auto* SourceGrant = Unchanged ? std::get_if<LanGrant>(&Unchanged->Message) : nullptr;
	if (!Expect("a declined arrival keeps the source actor, lease and map epoch active",
		PrepareResult && !*PrepareResult && SourceGrant && *SourceGrant == *FirstGrant &&
		Host.WorkerFor(Traveller) == Source && !Host.BeginWorkerCommand(Source)))
	{
		return false;
	}

	auto Stale = *Capture;
	++Stale.Capture->Roster[0].Actor.Body.Generation;
	auto Dead = *Capture;
	Dead.Capture->Roster[0].State.Alive = false;
	auto Unknown = *Capture;
	Unknown.Capture->Roster[0].Portal = PortalName::Parse("unconfigured");
	const xr_array OnlySource{Source};
	if (!Expect("the coordinator routes only a current living survivor, using an available configured destination",
		ReadTransferJournal(File, Subject).has_value() && Routes.Dispatch(Stale, Available, Host) == 0 &&
		Routes.Dispatch(Dead, Available, Host) == 0 && Routes.Dispatch(Unknown, Available, Host) == 0 &&
		Routes.Dispatch(*Capture, OnlySource, Host) == 0 && Routes.Dispatch(*Capture, Available, Host) == 1 &&
		Routes.Dispatch(*Capture, Available, Host) == 0))
	{
		return false;
	}
	const auto Prepare = Exchange(Host, TargetPipe, WorkerOperation::Prepare);
	if (!Prepare || Prepare->Reply.Command.Subject != Subject || Prepare->Reply.Command.Arrival != Arrival ||
		!Host.CompleteWorkerCommand(Target, *Prepare))
	{
		return false;
	}
	if (!Expect("an accepted prepare stops packet routing only for the life about to be fenced",
		!Host.WorkerFor(Traveller) && Host.BodyFor(Traveller) == Moving->Reply.Body && Host.WorkerFor(Companion) == Source))
	{
		return false;
	}
	const auto Fence = Exchange(Host, SourcePipe, WorkerOperation::Fence);
	const auto ExpectedFrozen = EncodeSurvivorSnapshot(FrozenSurvivor());
	if (!Expect("the fence captures exact survivor bytes and removes only the traveller on the source",
		Fence && ExpectedFrozen && Fence->Payload == *ExpectedFrozen && Host.CompleteWorkerCommand(Source, *Fence) &&
		ReadActor(SourcePipe, Moving->Reply, 1, false) && ReadActor(SourcePipe, Staying->Reply, 2, true)))
	{
		return false;
	}
	const auto Frozen = ReadTransferJournal(File, Subject);
	if (!Expect("the source fence reaches disk before the destination can activate",
		Frozen && !Frozen->Commit && Frozen->Recovery.Owner == Original && Frozen->Payload == Fence->Payload &&
		!Host.BeginWorkerCommand(Target)))
	{
		return false;
	}
	std::unique_ptr<WorkerIpcPump> ReplacementPipe;
	WorkerIpcPump* RecoveryPipe = &SourcePipe;
	std::optional<WorkerCommand> WithheldActivation;
	std::optional<TransferCommit> DurableCommit;
	if (AfterCommit)
	{
		const xr_array Available{Source, Target};
		Host.CommitReadyTransfers(Available);
		const auto Committed = ReadTransferJournal(File, Subject);
		const auto Activate = Host.BeginWorkerCommand(Target);
		if (!Expect("the committed destination lease and frozen bytes are durable before the activation request",
			Committed && Committed->Commit && Committed->Recovery.Owner.Worker == Target && Committed->Payload == Fence->Payload &&
			Activate && Host.IsCommittedActivation(Activate->Command) &&
			TargetPipe.BeginExchange(Activate->Command, Timeout, Activate->Snapshot)))
		{
			return false;
		}
		DurableCommit = Committed->Commit;
		WithheldActivation = Activate->Command;
		const auto Lost = Await([&] { return TargetPipe.Poll(); });
		if (!Expect("a worker applied the committed activation and exited before sending its receipt",
			Lost && std::holds_alternative<WorkerIpcFailure>(*Lost) && !Host.NeedsReplacement(Target) &&
			!Host.BeginWorkerCommand(Source) && !Host.BeginWorkerCommand(Replacement) &&
			ConfirmExit(Host, TargetPipe, WithheldExit) && Host.NeedsReplacement(Target)))
		{
			return false;
		}
		xr_array<TransportPeer, MaxLanSurvivors> Peers;
		if (!Expect("only the unassignable traveller is eligible for disconnect if the committed worker cannot be replaced",
			Host.UnassignablePeers(Peers) == 0 && Host.UnassignablePeers(Peers, Target) == 1 && Peers[0] == Traveller))
		{
			return false;
		}
		ReplacementPipe = std::make_unique<WorkerIpcPump>(Replacement, ReplacementArgs);
		Host.WorkerReplaced(Replacement);
		RecoveryPipe = ReplacementPipe.get();
	}
	else
	{
		TargetPipe.RequestStop();
		const xr_array Available{Source};
		Host.CommitReadyTransfers(Available);
		if (!Expect("a quarantined destination cannot commit or release the fence before exit is confirmed",
			ReadTransferJournal(File, Subject) == Frozen && !Host.BeginWorkerCommand(Source) && ConfirmExit(Host, TargetPipe, BeforeCommitExit)))
		{
			return false;
		}
	}
	const auto Recovered = Exchange(Host, *RecoveryPipe, WorkerOperation::Activate);
	const auto Recorded = ReadTransferJournal(File, Subject);
	if (WithheldActivation && !Expect("an old incarnation's activation receipt cannot finish the replacement lease",
		!Host.IsCommittedActivation(*WithheldActivation) &&
		!Host.CompleteWorkerCommand(Target, {{*WithheldActivation, true, 0, *Moving->Reply.Body}, {}})))
	{
		return false;
	}
	if (!Expect("the recovery lease is persisted with the correct owner, arrival and captured inventory",
		Recovered && !Host.IsCommittedActivation(Recovered->Reply.Command) && Recovered->Reply.Body &&
		Recovered->Reply.Body != Moving->Reply.Body && Recorded && Recorded->Recovery.Owner == Recovered->Reply.Command.Lease &&
		Recorded->Recovery.Owner.Worker == RecoveryPipe->Identity() && Recorded->Recovery.Owner.Generation > Original.Generation &&
		Recorded->Commit == DurableCommit && Recorded->Payload == Fence->Payload &&
		Recovered->Reply.Command.Arrival == (AfterCommit ? Arrival : 0u)))
	{
		return false;
	}
	const auto Recovery = Host.CompleteWorkerCommand(RecoveryPipe->Identity(), *Recovered);
	const auto* Grant = Recovery && *Recovery ? std::get_if<LanGrant>(&(**Recovery).Message) : nullptr;
	if (!Expect("the recovery activation reassigns the original connection to the surviving lease",
		Grant && (**Recovery).Peer == Traveller && Grant->Survivor == Subject &&
		Grant->Lease == Recovered->Reply.Command.Lease && Grant->ConnectionEpoch != FirstGrant->ConnectionEpoch &&
		Host.BodyFor(Traveller) == Recovered->Reply.Body && Host.WorkerFor(Traveller) == RecoveryPipe->Identity()))
	{
		return false;
	}
	Host.Disconnect(Traveller);
	const auto Reply = Join(Host, Rejoined, {1});
	const auto* Rejoin = Reply ? std::get_if<LanGrant>(&Reply->Message) : nullptr;
	return Expect("the survivor can later reconnect without creating another actor and the companion stays active",
		Rejoin && Rejoin->Survivor == Subject && Rejoin->Lease == Recovered->Reply.Command.Lease &&
		Host.BodyFor(Rejoined) == Recovered->Reply.Body && !Host.BeginWorkerCommand(Source) &&
		ReadActor(SourcePipe, Staying->Reply, 3, true) && ReadActor(*RecoveryPipe, Recovered->Reply, 4, true) &&
		ReadActor(SourcePipe, Moving->Reply, 5, false) &&
		SourcePipe.Stop() == 0 && (!ReplacementPipe || ReplacementPipe->Stop() == 0));
}
}

int Child(const char* Mode)
{
	if (!CoopWorkerStdio::UseBinaryStreams())
	{
		return 1;
	}
	const bool SourceLan = std::strcmp(Mode, "source_lan") == 0;
	const bool ReplacementLan = std::strcmp(Mode, "replacement_lan") == 0;
	const MapWorker Identity = SourceLan || std::strcmp(Mode, "source") == 0 ? Source :
		(ReplacementLan || std::strcmp(Mode, "replacement") == 0) ? Replacement : Target;
	const bool ExitAfterActivation = std::strcmp(Mode, "withhold") == 0;
	bool Withheld = false;
	Actors Backend(Identity, SourceLan || ReplacementLan || std::strcmp(Mode, "destination_lan") == 0);
	WorkerEndpoint Endpoint(Identity);
	for (;;)
	{
		const auto Status = Endpoint.Poll(Arrival, [](xr_span<u8> Bytes) {
			const auto Count = std::fread(Bytes.data(), 1, Bytes.size(), stdin);
			return PipeRead{Count ? PipeStatus::Data : (std::feof(stdin) ? PipeStatus::Closed : PipeStatus::Error), Count};
		}, [&](const Frame& Reply, xr_span<const u8> Payload) {
			const auto Command = DecodeReply(Reply);
			Withheld = ExitAfterActivation && Command && Command->Accepted && Command->Command.Operation == WorkerOperation::Activate;
			return !Withheld && std::fwrite(Reply.data(), 1, Reply.size(), stdout) == Reply.size() &&
				(Payload.empty() || std::fwrite(Payload.data(), 1, Payload.size(), stdout) == Payload.size()) && std::fflush(stdout) == 0;
		}, Backend);
		Backend.Advance();
		if (Status == WorkerPoll::Failed)
		{
			return Withheld ? WithheldExit : 1;
		}
		if (Status == WorkerPoll::Closed)
		{
			return std::strcmp(Mode, "destination") == 0 ? BeforeCommitExit : 0;
		}
	}
}

bool Run(const char* Executable)
{
	const auto Root = fs::temp_directory_path() / ("ixray-coop-durable-lanes-" + std::to_string(SDL_GetPerformanceCounter()));
	if (!fs::create_directories(Root / "before") || !fs::create_directory(Root / "after"))
	{
		return false;
	}
	const bool Before = CheckTransfer(Executable, Root / "before", false);
	const bool After = CheckTransfer(Executable, Root / "after", true);
	std::error_code Cleanup;
	fs::remove_all(Root, Cleanup);
	return Before && After;
}
}
