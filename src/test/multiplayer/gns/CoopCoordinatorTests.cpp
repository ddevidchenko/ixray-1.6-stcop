#include "CoopLanListener.h"
#include "../../../xrGame/Multiplayer/CoopRenderedSession.h"
#include "../../../xrGame/Multiplayer/FixedTickPlayerActions.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerCapture.h"
#include "CoopLanAdmission.h"
#include "CoopMapMessages.h"
#include "CoopWorkerInputState.h"
#include "CombatantBarrier.h"
#include "CoopWorkerEndpoint.h"
#include "GnsReliableSend.h"
#include "WorkerSurvivorSnapshot.h"
#include "../portable/Platform/CoopWorkerStdio.h"
#include "CoopWorkerProcess.h"
#include "CoopWorkerIpcPump.h"

#include <SDL3/SDL_init.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <fstream>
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

	constexpr MapWorker GameplayIdentity{1, 1};
	constexpr MapGameplayKey Read{Activation.Subject.World, GameplayIdentity, 1};
	WorkerProcess GameplayWorker(GameplayIdentity, Args, 100);
	if (!Expect("a slow gameplay snapshot does not wait in the coordinator pump",
		GameplayWorker.Pid() && GameplayWorker.BeginMapGameplay(Read, {}, 15000) &&
		GameplayWorker.PollMapGameplay().Status == WorkerExchangeStatus::Pending))
	{
		return false;
	}

	Client A, B;
	if (!Expect("two direct-IP peers can reach connected on the same socket while transfer and gameplay requests are pending",
		Connect(Runtime, A, Address) && Connect(Runtime, B, Address) && Until(5000, [&] {
			return Listener.Poll() && Worker.PollExchange().Status == WorkerExchangeStatus::Pending &&
				GameplayWorker.PollMapGameplay().Status == WorkerExchangeStatus::Pending &&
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
	Passed &= Expect("the closed listener releases the exact bind",
		Until(2000, [&] { return Contender.Open(Address); }) && Contender.Address() == Address);
	Passed &= Expect("both workers are still alive with requests pending after listener shutdown",
		!Worker.PollExit() && !GameplayWorker.PollExit() && Worker.PollExchange().Status == WorkerExchangeStatus::Pending &&
		GameplayWorker.PollMapGameplay().Status == WorkerExchangeStatus::Pending);
	GameplayWorker.RequestStop();
	Passed &= Expect("shutdown cancels the gameplay request",
		GameplayWorker.PollMapGameplay().Status == WorkerExchangeStatus::Failed && GameplayWorker.ForceStop(2000).has_value());
	Worker.RequestStop();
	Passed &= Expect("worker shutdown cancels the outstanding exchange without waiting for its deadline",
		Worker.PollExchange().Status == WorkerExchangeStatus::Failed && Worker.ForceStop(2000).has_value());
	return Passed;
}

bool SendHello(const Client& Peer, LanJoinKey Key, u32 Sequence,
	Wire::CompatibilityId Content = {}, Wire::CompatibilityId Rules = LanAdmissionRules)
{
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeClientHello({Sequence, {}, Content, Rules, "Co-op guest", Key}, Bytes);
	const auto View = Peer.Get();
	return Size && SubmitGnsReliableFrame(*View.Sockets, View.Connection, xr_span(Bytes).first(*Size)) == ReliableSendAttempt::Accepted;
}

template <class Decode, class Result = typename std::invoke_result_t<Decode, xr_span<const u8>>::value_type>
std::optional<Result> WaitForAdmissionReply(const Client& Peer, u32 Sequence, u32 Timeout, Decode Read)
{
	const auto View = Peer.Get();
	std::optional<Result> Answer;
	(void)Until(Timeout, [&] {
		SteamNetworkingMessage_t* Raw = nullptr;
		if (View.Sockets->ReceiveMessagesOnConnection(View.Connection, &Raw, 1) != 1)
		{
			return false;
		}
		const auto Release = [](SteamNetworkingMessage_t* Packet) { Packet->Release(); };
		const std::unique_ptr<SteamNetworkingMessage_t, decltype(Release)> Packet(Raw, Release);
		const auto Decoded = Read(xr_span(static_cast<const u8*>(Packet->m_pData), static_cast<std::size_t>(Packet->m_cbSize)));
		if (!Decoded || Decoded->MessageSequence != Sequence)
		{
			return false;
		}
		Answer = *Decoded;
		return true;
	});
	return Answer;
}

bool CheckAdmissionPeers(const Client& A, const Client& B, u32 FirstGrantTimeout)
{
	constexpr LanJoinKey KeyA{12, 4}, KeyB{78, 3};
	if (!SendHello(A, KeyA, 1) || !SendHello(A, KeyA, 1))
	{
		return false;
	}
	const auto First = WaitForAdmissionReply(A, 1, FirstGrantTimeout, DecodeLanGrant);
	if (!Expect("the first real GNS join gets a life and a lease after worker activation", First.has_value()))
	{
		std::puts("COOP-003 coordinator admission phase=missing");
		return false;
	}
	if (!SendHello(A, KeyA, 2) || !SendHello(B, KeyA, 3))
	{
		return false;
	}
	const auto Replay = WaitForAdmissionReply(A, 2, 3000, DecodeLanGrant);
	auto Expected = *First;
	Expected.MessageSequence = 2;
	const auto Refused = WaitForAdmissionReply(B, 3, 3000, Wire::DecodeAdmissionReject);
	if (!Expect("replay returns the original binding and a second connection cannot claim it",
		Replay == Expected && Refused && Refused->Reason == Wire::AdmissionRejectReason::CredentialsRejected) ||
		!SendHello(B, KeyB, 4))
	{
		return false;
	}
	const auto Second = WaitForAdmissionReply(B, 4, 5000, DecodeLanGrant);
	if (!Expect("a distinct profile gets its own life on the same worker",
		Second && First->Survivor.World == Second->Survivor.World && First->Survivor.Life == 1 && Second->Survivor.Life == 1 &&
		First->Survivor.Profile != Second->Survivor.Profile && First->ConnectionEpoch != Second->ConnectionEpoch &&
		First->Lease == MapLease{{0, 1}, 1} && First->Lease == Second->Lease))
	{
		return false;
	}
	std::printf("COOP-003 coordinator admission phase=verified first=%llu second=%llu replay=1 duplicate-rejected=1\n",
		static_cast<unsigned long long>(First->Survivor.Profile), static_cast<unsigned long long>(Second->Survivor.Profile));
	return true;
}

template <class Consumer>
bool ReceiveUntil(const Client& Peer, u32 Timeout, Consumer Consume)
{
	const auto View = Peer.Get();
	return Until(Timeout, [&] {
		for (u32 Count = 0; Count < 16; ++Count)
		{
			SteamNetworkingMessage_t* Raw = nullptr;
			if (View.Sockets->ReceiveMessagesOnConnection(View.Connection, &Raw, 1) != 1)
			{
				return false;
			}
			const auto Release = [](SteamNetworkingMessage_t* Packet) { Packet->Release(); };
			const std::unique_ptr<SteamNetworkingMessage_t, decltype(Release)> Packet(Raw, Release);
			if (Consume(xr_span(static_cast<const u8*>(Packet->m_pData), static_cast<std::size_t>(Packet->m_cbSize))))
			{
				return true;
			}
		}
		return false;
	});
}

bool SendFrame(const Client& Peer, xr_span<const u8> Bytes, bool Control)
{
	const auto View = Peer.Get();
	if (Control)
	{
		return SubmitGnsReliableFrame(*View.Sockets, View.Connection, Bytes) == ReliableSendAttempt::Accepted;
	}
	return SubmitGnsOutgoing(*View.Sockets, View.Connection, OutgoingTraffic::Command, Bytes) != GnsSendAttempt::Failed;
}

struct PlayablePeer
{
	JoinIdentity Identity;
	EntityRef Body;
	u64 Profile = 0;
	std::optional<CombatantBaseline> Baseline;
	std::optional<Wire::ServerJoinBarrier> Barrier;
	u32 Sequence = 0;

	bool SendInput(const Client& Peer, s8 Forward, s16 Pitch)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const UserCommand Command{Sequence++, 0, Forward, 0, 0, Pitch, 0};
		const auto Size = Wire::EncodePlayerInput({Identity, Sequence, Body}, xr_span(&Command, 1), {}, Bytes);
		return Size && SendFrame(Peer, xr_span(Bytes).first(*Size), false);
	}

	bool Acknowledge(const Client& Peer, JoinBarrier Selected)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Wire::EncodeReadyAcknowledgement({Identity, 2, Selected}, Bytes);
		return Size && SendFrame(Peer, xr_span(Bytes).first(*Size), true);
	}
};

std::optional<PlayablePeer> OpenMap(const Client& Peer, LanJoinKey Key, xr_string_view Map, u32 Timeout, bool ProbeEarly)
{
	PlayablePeer Result;
	if (!SendHello(Peer, Key, 1) || !ReceiveUntil(Peer, Timeout, [&](xr_span<const u8> Bytes) {
		const auto Assignment = DecodeLanMapAssignment(Bytes);
		if (!Assignment)
		{
			return false;
		}
		if (Assignment->MapName == Map && Assignment->MapVersion == "1.0" && Assignment->Grant.Lease == MapLease{{0, 1}, 1})
		{
			Result = {Assignment->Peer(), Assignment->Body, Assignment->Grant.Survivor.Profile};
		}
		return true;
	}) || !Result.Profile)
	{
		return {};
	}
	if (ProbeEarly && (!Result.Acknowledge(Peer, {1, 1, 1, 1}) || !Result.SendInput(Peer, 127, 4096)))
	{
		return {};
	}
	Result.Sequence = 0;
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Loaded = Wire::EncodeClientMapLoaded({Result.Identity, 3}, Bytes);
	if (!Loaded || !SendFrame(Peer, xr_span(Bytes).first(*Loaded), true))
	{
		return {};
	}
	xr_array<u8, MaxCombatantBaselineBytes> BaselineBytes;
	xr_array<u8, MaxCombatantBaselineBytes> BarrierBytes;
	BaselineStagingBudget Budget(BaselineBytes.size() + BarrierBytes.size(), 2);
	BaselineStaging BaselineStage(Result.Identity, BaselineBytes, std::move(*Budget.TryReserve(BaselineBytes.size())));
	std::optional<CombatantBarrierStaging> BarrierStage;
	bool Invalid = false;
	const bool Finished = ReceiveUntil(Peer, Timeout, [&](xr_span<const u8> Frame) {
		if (const auto Begin = Wire::DecodeBaselineBegin(Frame))
		{
			Invalid = !BaselineStage.Begin(*Begin);
		}
		else if (const auto Chunk = Wire::DecodeBaselineChunk(Frame))
		{
			Invalid = !BaselineStage.AddChunk(*Chunk);
		}
		else if (const auto End = Wire::DecodeBaselineEnd(Frame))
		{
			const auto Staged = BaselineStage.Finish(*End);
			if (Staged)
			{
				const auto Imported = CombatantBaseline::Decode(*Staged, Result.Identity, Staged->Manifest.GetBoundary());
				if (Imported)
				{
					Result.Baseline = *Imported;
				}
			}
			Invalid = !Result.Baseline;
		}
		else if (const auto Barrier = Wire::DecodeServerJoinBarrier(Frame))
		{
			Invalid = !Result.Baseline || BarrierStage.has_value() || Barrier->Identity != Result.Identity ||
				Barrier->Barrier.BaselineId != Result.Baseline->GetBoundary().BaselineId;
			if (!Invalid)
			{
				Result.Barrier = *Barrier;
				BarrierStage.emplace(Result.Identity, Barrier->Barrier, BarrierBytes, std::move(*Budget.TryReserve(BarrierBytes.size())));
			}
		}
		else if (const auto Chunk = Wire::DecodeCombatantBarrierChunk(Frame))
		{
			Invalid = !BarrierStage || !BarrierStage->AddChunk(*Chunk);
			if (!Invalid)
			{
				if (const auto Captured = BarrierStage->Finish())
				{
					return std::ranges::any_of(Captured->GetRecords(), [&](const auto& Entry) {
						return Wire::GetPublicCombatantState(Entry).Body == Result.Body;
					});
				}
			}
		}
		else if (Wire::DecodeAdmissionReject(Frame) || DecodeCoopControlReady(Frame) || Wire::CombatantSnapshotBatch::Decode(Frame))
		{
			Invalid = true;
		}
		return Invalid;
	});
	return Finished && !Invalid && Result.Barrier ? std::optional(Result) : std::nullopt;
}

bool OpenControls(PlayablePeer& Actor, const Client& Peer, u32 Timeout)
{
	return Actor.Acknowledge(Peer, Actor.Barrier->Barrier) && ReceiveUntil(Peer, Timeout, [&](xr_span<const u8> Bytes) {
		const auto Ready = DecodeCoopControlReady(Bytes);
		return Ready && Ready->Identity == Actor.Identity && Ready->Barrier == Actor.Barrier->Barrier;
	});
}

SurvivorEquipment FixtureEquipment(std::size_t Index)
{
	if (Index == 0)
	{
		return {2, EquippedFirearmState{30, 81, *EquipmentSection::Parse("wpn_pm"), 6, 1, 7}};
	}
	return {3, EquippedFirearmState{38, 91, *EquipmentSection::Parse("wpn_ak74"), 9, 0, 51}};
}

OwnerInventoryItems FixtureInventory(std::size_t Index)
{
	const auto Section = *EquipmentSection::Parse(Index == 0 ? "wpn_pm" : "wpn_ak74");
	OwnerInventoryItems Items;
	const u16 Count = Index == 0 ? MaxOwnerInventoryItems : 2;
	for (u16 Item = 0; Item < Count; ++Item)
	{
		Items.push_back({static_cast<u16>(Item + 100), 0x100000008ull + Item + Index,
			Section, .625f, InventoryPlace::Ruck, 0, Item == 0});
	}
	return Items;
}

bool CheckProcessedAction(const PlayablePeer& Player, const Client& Sender, const Client& Observer)
{
	const InputAction Action{0, 0, InputActionKind::FirePress, 0};
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodePlayerInput({Player.Identity, Player.Sequence + 1, Player.Body}, {}, {&Action, 1}, Bytes);
	if (!Size)
	{
		return false;
	}

	const auto AwaitResult = [&](std::optional<u32> After) {
		std::optional<Wire::PlayerActionResult> Result;
		(void)Until(1500, [&] {
			return SendFrame(Sender, xr_span(Bytes).first(*Size), false) &&
				ReceiveUntil(Sender, 100, [&](xr_span<const u8> Frame) {
					const auto Candidate = Wire::DecodeActionResult(Frame);
					if (Candidate && Candidate->Identity == Player.Identity && Candidate->Body == Player.Body &&
						Candidate->Result.Id == Action.Id && (!After || Candidate->MessageSequence > *After))
					{
						Result = *Candidate;
					}
					return Result.has_value();
				});
		});
		return Result;
	};

	const auto First = AwaitResult(std::nullopt);
	if (!Expect("the coordinator forwards the fixture's committed action result to its owning peer",
		First && First->Result.Outcome == ActionOutcome::Accepted && First->Result.ShotId == 7))
	{
		return false;
	}
	const auto Replay = AwaitResult(First->MessageSequence);
	auto AfterShot = FixtureEquipment(0);
	--AfterShot.Firearm->Magazine;
	return Expect("a peer retry returns the cached outcome through the coordinator and subprocess",
		Replay && Replay->Result == First->Result) &&
		Expect("one committed shot consumes one loaded round and leaves reserve intact even after a retry",
			ReceiveUntil(Sender, 1000, [&](xr_span<const u8> Frame) {
				const auto Sample = Wire::DecodeCoopPlayerEquipment(Frame);
				return Sample && Sample->Identity == Player.Identity && Sample->Body == Player.Body &&
					Sample->MessageSequence > Replay->MessageSequence && Sample->Tick >= First->Result.Tick && Sample->Value == AfterShot;
			})) &&
		Expect("the other peer receives no action result",
			!ReceiveUntil(Observer, 125, [](xr_span<const u8> Frame) { return Wire::DecodeActionResult(Frame).has_value(); }));
}

bool CheckReplicationPeers(const Client& A, const Client& B, xr_string_view Map, u32 Timeout, bool VerifyActions)
{
	constexpr LanJoinKey KeyA{12, 4}, KeyB{78, 3};
	auto First = OpenMap(A, KeyA, Map, Timeout, true);
	if (!Expect("A receives a scoped one-actor baseline with neutral look despite early input",
		First && First->Baseline->GetRecords().size() == 1 &&
		Wire::GetPublicCombatantState(First->Baseline->GetRecords()[0]).AimPitch == 0))
	{
		return false;
	}
	const auto Original = Wire::GetPublicCombatantState(First->Baseline->GetRecords()[0]).Position;
	const auto Distance = [&](const Wire::PublicCombatantState& State) {
		return std::hypot(State.Position[0] - Original[0], State.Position[2] - Original[2]);
	};
	if (!Expect("A acknowledges the full barrier and receives worker-backed readiness", OpenControls(*First, A, Timeout)))
	{
		return false;
	}
	bool Moving = Until(5000, [&] {
		return First->SendInput(A, 127, 1024) && ReceiveUntil(A, 75, [&](xr_span<const u8> Bytes) {
			const auto Batch = Wire::CombatantSnapshotBatch::Decode(Bytes);
			return Batch && Batch->GetHeader().Identity == First->Identity &&
				std::ranges::any_of(Batch->GetRecords(), [&](const auto& Entry) {
					const auto& State = Wire::GetPublicCombatantState(Entry);
					return State.Body == First->Body && State.AimPitch == 1024 && Distance(State) > .35f;
				});
		});
	});
	if (!Expect("worker-owned movement reaches the client through live snapshots", Moving))
	{
		return false;
	}
	(void)First->SendInput(A, 0, 1024);
	auto Second = OpenMap(B, KeyB, Map, Timeout, false);
	if (!Expect("B joins later and sees A away from its original spawn in its baseline",
		Second && First->Body != Second->Body && Second->Baseline->GetRecords().size() == 2 &&
		std::ranges::any_of(Second->Baseline->GetRecords(), [&](const auto& Entry) {
			const auto& State = Wire::GetPublicCombatantState(Entry);
			return State.Body == First->Body && Distance(State) > .25f;
		})))
	{
		return false;
	}
	std::optional<CatchUpSpawn> Spawn;
	if (!Expect("A gets a reliable spawn with B's body on its existing baseline",
		ReceiveUntil(A, Timeout, [&](xr_span<const u8> Bytes) {
			const auto Event = DecodeCatchUpSpawn(Bytes);
			if (Event && Wire::GetPublicCombatantState(Event->Snapshot).Body == Second->Body && Event->Identity == First->Identity)
			{
				Spawn = *Event;
			}
			return Spawn.has_value();
		}) && Spawn->BaselineId == First->Baseline->GetBoundary().BaselineId && OpenControls(*Second, B, Timeout)))
	{
		return false;
	}
	const bool Observed = Until(4000, [&] {
		return Second->SendInput(B, 0, -2048) && ReceiveUntil(A, 75, [&](xr_span<const u8> Bytes) {
			const auto Batch = Wire::CombatantSnapshotBatch::Decode(Bytes);
			return Batch && Batch->GetHeader().Identity == First->Identity &&
				Batch->GetHeader().RequiredEventWatermark == Spawn->StateEventSequence &&
				std::ranges::any_of(Batch->GetRecords(), [&](const auto& Entry) {
					const auto& State = Wire::GetPublicCombatantState(Entry);
					return State.Body == Second->Body && State.AimPitch == -2048;
				});
		});
	});
	if (!Expect("A observes B's worker-applied input after B's reliable spawn", Observed))
	{
		return false;
	}
	if (VerifyActions && !CheckProcessedAction(*First, A, B))
	{
		return false;
	}
	std::printf("COOP-003 coordinator replication phase=verified first=%llu second=%llu capture=%u watermark=%u\n",
		static_cast<unsigned long long>(First->Profile), static_cast<unsigned long long>(Second->Profile),
		Second->Baseline->GetBoundary().CaptureTick, Spawn->StateEventSequence);
	return true;
}

class RenderedPeer final : private ICoopRenderedWorld, private ICoopClientPackets
{
public:
	explicit RenderedPeer(const Client& Peer) noexcept : Peer(Peer), Session(*this) {}

	bool Start(const LanJoinKey& Key) noexcept { return Session.Start(Key, SDL_GetTicks()); }

	bool Pump()
	{
		if (!Session.PumpOutput(*this, SDL_GetTicks()))
		{
			return false;
		}
		bool Valid = true;
		(void)ReceiveUntil(Peer, 0, [&](xr_span<const u8> Packet) {
			Valid = Session.Receive(Packet, SDL_GetTicks());
			return !Valid;
		});
		return Valid && (HoldMount || !HasPendingMap() || Session.LoadPendingMap(SDL_GetTicks()));
	}

	[[nodiscard]] std::optional<f32> OwnHealth() const noexcept { return Session.OwnHealth(); }
	[[nodiscard]] std::optional<SurvivorConditions> OwnConditions() const noexcept { return Session.OwnConditions(); }
	[[nodiscard]] std::optional<SurvivorEquipment> OwnEquipment() const noexcept { return Session.OwnEquipment(); }
	[[nodiscard]] const OwnerInventoryRevision* OwnInventory() const noexcept { return Session.OwnInventory(); }

	bool Move(s8 Forward)
	{
		return Session.SendInput(*this, {Target, {NextInput++, 0, Forward, 0, 0, 0, 0}});
	}

	bool HasPendingMap() const noexcept { return Session.HasPendingMap(); }
	bool HoldMount = false;
	JoinBarrier ReadyBarrier{};
	bool Ready() const noexcept { return Session.State() == RenderedCoopState::Active; }
	xr_string_view ExpectedMap = "replication_source";
	u32 Opens = 0;
	u32 Closes = 0;
	u32 Baselines = 0;
	u32 Binds = 0;
	u32 Spawns = 0;
	u32 Retires = 0;
	u32 InputPackets = 0;
	u32 LastPoseTick = 0;
	ActorAssignment Target{};
	xr_array<Wire::PublicCombatantState, 2> Actors{};
	std::optional<Wire::StalkerCombatantSnapshot> Stalker;
	u32 LastStalkerTick = 0;

private:
	bool OpenMap(const LanMapAssignment& Assignment) noexcept override
	{
		++Opens;
		return Assignment.MapName == ExpectedMap && Assignment.MapVersion == "1.0";
	}

	void CloseMap() noexcept override
	{
		++Closes;
		LastPoseTick = 0;
		LastStalkerTick = 0;
		Actors = {};
		Stalker.reset();
	}

	bool ApplyRoster(xr_span<const Wire::CombatantSnapshot> Records, bool Initial) noexcept override
	{
		if (Initial)
		{
			++Baselines;
		}
		Actors = {};
		Stalker.reset();
		for (const auto& Record : Records)
		{
			if (!WriteRecord(Record))
			{
				return false;
			}
		}
		return true;
	}

	bool Spawn(const Wire::CombatantSnapshot& Snapshot) noexcept override
	{
		++Spawns;
		return WriteRecord(Snapshot);
	}

	bool Retire(EntityRef Body) noexcept override
	{
		if (Stalker && Stalker->State.Body == Body)
		{
			Stalker.reset();
			LastStalkerTick = 0;
			++Retires;
			return true;
		}
		const auto Actor = std::ranges::find(Actors, Body, &Wire::PublicCombatantState::Body);
		if (Actor == Actors.end())
		{
			return false;
		}
		*Actor = {};
		++Retires;
		return true;
	}

	bool ApplyPose(const Wire::SnapshotBatchHeader& Header, const Wire::CombatantSnapshot& Snapshot) noexcept override
	{
		if (std::holds_alternative<Wire::StalkerCombatantSnapshot>(Snapshot))
		{
			LastStalkerTick = Header.ServerTick;
		}
		else
		{
			LastPoseTick = Header.ServerTick;
		}
		return WriteRecord(Snapshot);
	}

	bool EnableControls(ActorAssignment Assignment, JoinBarrier Barrier, const ClientCatchUp& CatchUp) noexcept override
	{
		++Binds;
		Target = Assignment;
		ReadyBarrier = Barrier;
		return CatchUp.GetAppliedBarrier() == Barrier;
	}

	void PresentViewCues(EntityRef, const ViewCues&) noexcept override {}

	bool WriteRecord(const Wire::CombatantSnapshot& Record) noexcept
	{
		if (const auto* Npc = std::get_if<Wire::StalkerCombatantSnapshot>(&Record))
		{
			Stalker = *Npc;
			return true;
		}
		const auto& State = Wire::GetPublicCombatantState(Record);
		if (!State.Participant.Value || State.Participant.Value > Actors.size())
		{
			return false;
		}
		Actors[State.Participant.Value - 1] = State;
		return true;
	}

	ReliableSendAttempt SendControl(xr_span<const u8> Packet) noexcept override
	{
		const auto View = Peer.Get();
		return SubmitGnsReliableFrame(*View.Sockets, View.Connection, Packet);
	}

	ReliableSendAttempt SendCommand(xr_span<const u8> Packet) noexcept override
	{
		++InputPackets;
		return SendFrame(Peer, Packet, false) ? ReliableSendAttempt::Accepted : ReliableSendAttempt::Failed;
	}

	const Client& Peer;
	RenderedCoopSession Session;
	u32 NextInput = 0;
};

constexpr SurvivorConditions FirstConditions{.75f, .125f, .5f, 1.f};
constexpr SurvivorConditions SecondConditions{.5f, .25f, .75f, .875f};

constexpr char StalkerFixtureMap[] = "stalker_source";
constexpr EntityRef FixtureStalkerBody{101, 15, 15};

Wire::StalkerCombatantSnapshot FixtureStalker(u32 Tick)
{
	return {{.Participant = CoopNpcParticipant(FixtureStalkerBody.ObjectId), .Body = FixtureStalkerBody, .BodyProfileId = 7,
		.Position = {6.f + static_cast<f32>(Tick % 32) / 8.f, 2.f, 3.f}, .Velocity = {1.f, 0.f, 0.f}}, 9,
		{3, static_cast<u16>(Tick), 0}, {}, Wire::SnapshotRootMotion::Simulation, Wire::SnapshotTraversal::None, 0};
}

bool CheckRenderedSessions(Client& A, Client& B, xr_string_view Map)
{
	constexpr Wire::CompatibilityId ContentRules{'C', 'O', 'O', 'P', 4};
	if (!SendHello(A, {1}, 9, {0x12}, ContentRules))
	{
		return false;
	}
	const auto Rejection = WaitForAdmissionReply(A, 9, 3000, Wire::DecodeAdmissionReject);
	if (!Expect("the live coordinator refuses a pinned guest when the host has no content ID",
		Rejection && Rejection->Reason == Wire::AdmissionRejectReason::IncompatibleContent))
	{
		return false;
	}
	RenderedPeer First(A), Second(B);
	First.ExpectedMap = Second.ExpectedMap = Map;
	if (!Expect("the rendered client protocol opens the assigned map and binds after the actual coordinator confirms",
		First.Start({1}) && Until(3000, [&] { return First.Pump() && First.Ready(); }) &&
		First.Opens == 1 && First.Baselines == 1 && First.Binds == 1))
	{
		return false;
	}
	if (!Expect("client input changes the first worker pose before the second client loads",
		Until(2000, [&] { return First.Move(127) && First.Pump() && First.Actors[0].Position[2] > .4f; }) &&
		First.Move(0) && Second.Start({2})))
	{
		return false;
	}
	if (!Expect("two rendered sessions share a worker without reloading the first map",
		Until(3000, [&] { return First.Pump() && Second.Pump() && Second.Ready() && First.Spawns == 1; }) &&
		First.Opens == 1 && First.Baselines == 1 && First.Binds == 1 && Second.Opens == 1 &&
		Second.Actors[0].Body == First.Target.Body && Second.Actors[0].Position[2] > .25f))
	{
		return false;
	}
	if (Map == StalkerFixtureMap && !Expect("the late peer's mixed roster includes the stalker and both peers apply its same committed pose",
		Second.Stalker && Second.Stalker->State.Body == FixtureStalkerBody &&
		Until(2000, [&] {
			return First.Pump() && Second.Pump() && First.LastStalkerTick && First.LastStalkerTick == Second.LastStalkerTick &&
				First.Stalker == FixtureStalker(First.LastStalkerTick) && First.Stalker == Second.Stalker;
		})))
	{
		return false;
	}
	if (!Expect("each owner receives its own worker health, conditions and gear over the real GNS connection",
		Until(1500, [&] {
			return First.Pump() && Second.Pump() && First.OwnHealth() == .75f && Second.OwnHealth() == .5f &&
				First.OwnConditions() == FirstConditions && Second.OwnConditions() == SecondConditions &&
				First.OwnEquipment() == FixtureEquipment(0) && Second.OwnEquipment() == FixtureEquipment(1);
		})))
	{
		return false;
	}
	if (!Expect("each rendered peer sees the other's equipped weapon profile",
		Until(1500, [&] {
			return First.Pump() && Second.Pump() && First.Actors[1].WeaponProfileId == 2046944162u &&
				Second.Actors[0].WeaponProfileId == 4052507450u;
		})))
	{
		return false;
	}
	const auto FirstItems = FixtureInventory(0);
	const auto SecondItems = FixtureInventory(1);
	if (!Expect("two real clients receive only their complete private inventories, including a full pack",
		Until(3500, [&] {
			return First.Pump() && Second.Pump() && First.OwnInventory() && Second.OwnInventory() &&
				First.OwnInventory()->Items == FirstItems && Second.OwnInventory()->Items == SecondItems;
		})))
	{
		return false;
	}
	const auto OriginalA = Second.Actors[0].Position[2];
	const auto OriginalB = First.Actors[1].Position[2];
	if (!Expect("both client sessions apply live snapshots for their own actor and the other survivor",
		Until(2600, [&] { return First.Move(127) && Second.Move(127) && First.Pump() && Second.Pump() &&
			Second.Actors[0].Position[2] > OriginalA + .25f && First.Actors[1].Position[2] > OriginalB + .25f; })))
	{
		return false;
	}
	B.Close();
	const auto Before = First.Actors[0].Position[2];
	return Expect("the remaining rendered session can submit input and receive poses after its peer disconnects",
		Until(1800, [&] { return First.Move(127) && First.Pump() && First.Actors[0].Position[2] > Before + .25f; }));
}

bool CheckRenderedReplacementGns()
{
	LanRuntime Runtime;
	LanListener Listener(Runtime);
	SteamNetworkingIPAddr Loopback{};
	Loopback.SetIPv4(0x7f000001, 0);
	Client Connection;
	if (!Listener.Open(Loopback) || !Connect(Runtime, Connection, *Listener.Address()) || !Until(2000, [&] {
		return Listener.Poll() && Connected(Connection) && Listener.Peers().size() == 1;
	}))
	{
		return false;
	}
	const auto OriginalPeer = Listener.Peers().front();
	const auto OriginalHandle = Connection.Get().Connection;
	RenderedPeer Guest(Connection);
	struct Received
	{
		TransportPeer Peer;
		std::optional<JoinIdentity> Loaded;
		std::optional<JoinIdentity> Ready;
		u32 Hellos = 0;
		bool Changed = false;
	};
	Received Input{OriginalPeer};
	const auto PollGuest = [&](auto Condition) {
		return Until(2000, [&] {
			return Guest.Pump() && Listener.Poll([](void* Context, const TransportEvent& Event) noexcept {
				auto& Input = *static_cast<Received*>(Context);
				Input.Changed |= Event.Peer != Input.Peer || Event.Kind == TransportEventKind::Disconnected;
				if (Event.Kind == TransportEventKind::Packet)
				{
					const auto Packet = Event.GetPayload();
					Input.Hellos += Wire::DecodeClientHello(Packet).has_value();
					if (const auto Loaded = Wire::DecodeClientMapLoaded(Packet))
					{
						Input.Loaded = Loaded->Identity;
					}
					if (const auto Ready = Wire::DecodeReadyAcknowledgement(Packet))
					{
						Input.Ready = Ready->Identity;
					}
				}
			}, &Input) && Condition();
		});
	};
	if (!Expect("one GNS client sends its hello on the original peer", Guest.Start({1}) && PollGuest([&] { return Input.Hellos == 1; })))
	{
		return false;
	}
	const auto Send = [&](auto Frame, auto Encode) {
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Encode(Frame, Bytes);
		return Size && Listener.Send(OriginalPeer, xr_span(Bytes).first(*Size)) == ReliableSendAttempt::Accepted;
	};
	constexpr TransferSubject Survivor{{41, 1}, 1, 1};
	constexpr EntityRef Body{3, 5, Survivor.Life};
	constexpr JoinBarrier Barrier{1, 1, 20, 1};
	const Wire::CombatantSnapshot Record = Wire::HumanCombatantSnapshot{{
		.Participant = {1}, .Body = Body, .BodyProfileId = CoopSurvivorBodyProfile, .Position = {1, 2, 3}}};
	xr_array<u8, MaxCombatantBaselineBytes> Bytes;
	const auto Manifest = EncodeCombatantBaseline({Barrier.BaselineId, Barrier.SnapshotTick, Barrier.EventWatermark}, xr_span(&Record, 1), Bytes);
	if (!Manifest)
	{
		return false;
	}
	const auto Payload = xr_span(Bytes).first(Manifest->ByteCount);
	for (u32 Epoch = 1; Epoch <= 3; ++Epoch)
	{
		const bool IsDestination = Epoch == 2;
		Guest.ExpectedMap = IsDestination ? "replication_target" : "replication_source";
		const LanMapAssignment Assignment{{Survivor, {{IsDestination ? 1u : 0u, 1}, Epoch}, Epoch, 1}, Body, Guest.ExpectedMap, "1.0"};
		const auto Peer = Assignment.Peer();
		if (!Expect("each assignment and readiness barrier use the same physical GNS connection",
			Send(Assignment, EncodeLanMapAssignment) && PollGuest([&] { return Input.Loaded == Peer; }) && !Guest.Ready() &&
			Send(Wire::BaselineBegin{Peer, 1, *Manifest}, Wire::EncodeBaselineBegin) &&
			Send(Wire::BaselineChunk{Peer, 2, Barrier.BaselineId, 0, Payload}, Wire::EncodeBaselineChunk) &&
			Send(Wire::BaselineEnd{Peer, 3, Barrier.BaselineId}, Wire::EncodeBaselineEnd) &&
			Send(Wire::ServerJoinBarrier{Peer, 4, Barrier}, Wire::EncodeServerJoinBarrier) &&
			Send(Wire::CombatantBarrierChunk{Peer, 5, Barrier, Manifest->ByteCount, 1, 0, Payload}, Wire::EncodeCombatantBarrierChunk) &&
			PollGuest([&] { return Input.Ready == Peer; }) && Send(Wire::ServerJoinBarrier{Peer, 6, Barrier}, EncodeCoopControlReady) &&
			PollGuest([&] { return Guest.Ready(); }) && Guest.Target.Peer == Peer && Guest.Opens == Epoch && Guest.Closes == Epoch - 1))
		{
			return false;
		}
	}
	return Expect("the replacement completed three map scopes with one socket, one hello and no peer replacement",
		!Input.Changed && Input.Hellos == 1 && Connection.Get().Connection == OriginalHandle &&
		Listener.Peers().size() == 1 && Listener.Peers().front() == OriginalPeer && Guest.Baselines == 3 && Guest.Binds == 3);
}

struct RenderedMutantFixture
{
	xr_array<f32, 3> Survivor;
	xr_array<f32, 3> Mutant;
	f32 Yaw = 0.f;
};

std::optional<RenderedMutantFixture> ReadRenderedMutantFixture()
{
	std::ifstream Input("coop-mutant-checkpoint.txt");
	RenderedMutantFixture Fixture{};
	if (!(Input >> Fixture.Survivor[0] >> Fixture.Survivor[1] >> Fixture.Survivor[2] >>
		Fixture.Mutant[0] >> Fixture.Mutant[1] >> Fixture.Mutant[2] >> Fixture.Yaw))
	{
		return {};
	}
	const auto Finite = [](f32 Value) { return std::isfinite(Value); };
	return Finite(Fixture.Yaw) && std::ranges::all_of(Fixture.Survivor, Finite) && std::ranges::all_of(Fixture.Mutant, Finite)
		? std::optional(Fixture) : std::nullopt;
}

class FixtureActors final : public IWorkerSurvivors
{
public:
	FixtureActors(bool Playable, bool WithStalker, std::optional<RenderedMutantFixture> MutantFixture) noexcept
		: Playable(Playable), WithStalker(WithStalker), MutantFixture(MutantFixture)
	{
		(void)Map.Initialize([] { return true; });
		PublishStalker(Map.CompletedFixedTick());
		PublishMutant(Map.CompletedFixedTick());
	}

	bool Restore(const WorkerCommand& Command, xr_span<const u8> Payload) noexcept override
	{
		const auto Snapshot = DecodeSurvivorSnapshot(Payload);
		if (!Snapshot || *Snapshot != SurvivorSnapshot{} || RestoreCount == Survivors.size() ||
			std::ranges::find(Survivors, Command.Subject) != Survivors.end())
		{
			return false;
		}
		Equipment[RestoreCount] = FixtureEquipment(RestoreCount);
		Survivors[RestoreCount++] = Command.Subject;
		return true;
	}

	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand&) noexcept override
	{
		return {};
	}

	std::optional<EntityRef> BodyFor(const WorkerCommand& Command) noexcept override
	{
		return Playable ? std::optional(EntityRef{static_cast<u16>(Command.Subject.Profile), 7, Command.Subject.Life}) : std::nullopt;
	}

	std::optional<u32> CompletedGameplayTick() const noexcept override { return Playable ? std::optional(Tick()) : std::nullopt; }

	xr_span<const Wire::StalkerCombatantSnapshot> ReadPublicStalkers(u32 Completed) const noexcept override
	{
		return Stalkers.Read(Completed);
	}

	xr_span<const Wire::MutantCombatantSnapshot> ReadPublicMutants(u32 Completed) const noexcept override
	{
		return MutantFixture && Completed == Tick() ? xr_span(&Mutant, 1) : xr_span<const Wire::MutantCombatantSnapshot>{};
	}

	bool ApplyGameplay(const GameplayRequest& Request, GameplayReply& Reply) noexcept override
	{
		const auto Index = Request.Address.Subject.Profile - 1;
		if (Index >= RestoreCount)
		{
			return false;
		}
		auto& Lane = Inputs[Index];
		switch (Request.Address.Operation)
		{
		case GameplayOperation::BindInput:
		{
			const auto& Address = Request.Address;
			if (!Lane.Bind(Address.ConnectionEpoch))
			{
				return false;
			}
			if (ActionEpochs[Index] != Address.ConnectionEpoch)
			{
				const MapActor Actor{Address.Subject.Profile, Address.Lease.Generation, Address.Body};
				Actions[Index].emplace(Map, Actor, Address.ConnectionEpoch, 8);
				ActionEpochs[Index] = Address.ConnectionEpoch;
			}
			if (MutantFixture && Index == 0 && !MutantStarted)
			{
				MutantStarted = std::chrono::steady_clock::now();
			}
			return true;
		}
		case GameplayOperation::SubmitInput: return Lane.Stage(Request.Address.ConnectionEpoch, Request.Input, Tick());
		case GameplayOperation::ReadInventory:
			Reply.Inventory = FixtureInventory(Index);
			return true;
		case GameplayOperation::ReadActor:
			if (MutantFixture)
			{
				Reply.Snapshot = ActorSnapshot{.Tick = Tick(), .Position = MutantFixture->Survivor, .Yaw = MutantFixture->Yaw,
					.LastAppliedInput = Lane.LastApplied(), .Alive = true, .Health = 1.f};
				return true;
			}
			Reply.Snapshot = ActorSnapshot{.Tick = Tick(), .Position = {0, 0, Positions[Index]}, .Pitch = Pitches[Index],
				.LastAppliedInput = Lane.LastApplied(), .Alive = true, .Health = Index == 0 ? .75f : .5f,
				.Conditions = Index == 0 ? FirstConditions : SecondConditions, .Equipment = Equipment[Index],
				.WeaponProfileId = Index == 0 ? 4052507450u : 2046944162u};
			return true;
		}
		return false;
	}

	void StageAction(const MapActionInput& Input) noexcept override
	{
		(void)Actions[Input.Actor.Profile - 1]->Stage(Input);
	}

	std::optional<ActionResultSubmission> PeekActionResult(const MapActor& Actor, u32) noexcept override
	{
		return Actions[Actor.Profile - 1]->PeekSubmission();
	}

	void ConfirmActionResult(const MapActor& Actor, const ActionResultSubmission& Receipt) noexcept override
	{
		(void)Actions[Actor.Profile - 1]->ConfirmSubmission(Receipt);
	}

	void Advance()
	{
		(void)Map.TickFixedPhases(std::chrono::milliseconds(20), [&](TickPhaseContext Phase) {
			if (Phase.Phase == TickPhase::Decisions)
			{
				for (std::size_t Index = 0; Index < RestoreCount; ++Index)
				{
					if (const auto Command = Inputs[Index].Consume(static_cast<u32>(Phase.Tick)))
					{
						Positions[Index] += Command->Forward / 512.f;
						Pitches[Index] = Command->Pitch * (3.14159265f / 32768.f);
					}
				}
			}
			if (Phase.Phase == TickPhase::Weapons)
			{
				for (std::size_t Index = 0; Index < RestoreCount; ++Index)
				{
					if (Actions[Index])
					{
						(void)Actions[Index]->RunNext([&](u64, const InputAction& Action) {
							auto& Firearm = Equipment[Index].Firearm;
							if (Action.Kind == InputActionKind::FirePress && Firearm && Firearm->Magazine)
							{
								--Firearm->Magazine;
							}
							return ActionDecision{true, 0, 7};
						});
					}
				}
			}
			return true;
		}, [this](u64 Completed) {
			PublishStalker(Completed);
			PublishMutant(Completed);
		});
	}

	std::size_t RestoreCount = 0;

private:
	[[nodiscard]] u32 Tick() const noexcept { return static_cast<u32>(Map.CompletedFixedTick()); }

	void PublishStalker(u64 Completed) noexcept
	{
		if (!WithStalker)
		{
			return;
		}
		const auto Phase = static_cast<f32>(static_cast<u16>(Completed)) / 65535.f;
		const WorkerStalkerObservation Sample{.Life = {FixtureStalkerBody.ObjectId, FixtureStalkerBody.Generation},
			.Profile = {7, 9}, .Position = {6.f + static_cast<f32>(Completed % 32) / 8.f, 2.f, 3.f},
			.Velocity = {1.f, 0.f, 0.f}, .Locomotion = {3, Phase, &Stalkers, 1}};
		if (!Stalkers.Commit(Completed, xr_span(&Sample, 1)))
		{
			Map.Stop();
		}
	}

	void PublishMutant(u64 Completed) noexcept
	{
		if (!MutantFixture)
		{
			return;
		}
		constexpr EntityRef Body{40, 4, 4};
		const auto Elapsed = std::chrono::steady_clock::now() - MutantStarted.value_or(std::chrono::steady_clock::now());
		using namespace std::chrono_literals;
		u8 Flags = 0;
		if (Elapsed >= 30s)
		{
			Flags = Wire::SnapshotMutantDead;
		}
		else if (Elapsed >= 18s && Elapsed < 24s)
		{
			Flags = static_cast<u8>(Wire::SnapshotMutantVisibility::Hidden);
		}
		Mutant = {.State = {.Participant = CoopNpcParticipant(Body.ObjectId), .Body = Body, .BodyProfileId = 19,
			.Position = MutantFixture->Mutant, .Flags = Flags}, .AnimationProfileId = 32,
			.Locomotion = Flags == Wire::SnapshotMutantDead ? Wire::SnapshotAnimationChannel{} :
				Wire::SnapshotAnimationChannel{3, static_cast<u16>(Completed * 427), 1}};
	}

	bool Playable;
	bool WithStalker;
	std::optional<RenderedMutantFixture> MutantFixture;
	std::optional<std::chrono::steady_clock::time_point> MutantStarted;
	Wire::MutantCombatantSnapshot Mutant{};
	WorkerStalkerCapture Stalkers;
	xr_array<TransferSubject, 2> Survivors{};
	xr_array<WorkerInputState, 2> Inputs;
	AuthoritativeMap Map{AuthoritativeMap::TickMode::FixedStep};
	xr_array<std::optional<FixedTickPlayerActions>, 2> Actions;
	xr_array<u32, 2> ActionEpochs{};
	xr_array<f32, 2> Positions{};
	xr_array<f32, 2> Pitches{};
	xr_array<SurvivorEquipment, 2> Equipment;
};

int CheckFixtureWorker(MapWorker Worker, bool Playable = false, std::size_t ExpectedRestores = 2, bool WithStalker = false,
	std::optional<RenderedMutantFixture> MutantFixture = {})
{
	if (!CoopWorkerStdio::UseBinaryStreams())
	{
		return 1;
	}
	FixtureActors Actors(Playable, WithStalker, MutantFixture);
	WorkerEndpoint Endpoint(Worker);
	for (;;)
	{
		const auto Status = Endpoint.Poll(1, [](xr_span<u8> Bytes) {
			const auto Count = std::fread(Bytes.data(), 1, Bytes.size(), stdin);
			return PipeRead{Count ? PipeStatus::Data : (std::feof(stdin) ? PipeStatus::Closed : PipeStatus::Error), Count};
		}, [](const Frame& Reply, xr_span<const u8> Payload) {
			return std::fwrite(Reply.data(), 1, Reply.size(), stdout) == Reply.size() &&
				(Payload.empty() || std::fwrite(Payload.data(), 1, Payload.size(), stdout) == Payload.size()) && std::fflush(stdout) == 0;
		}, Actors);
		Actors.Advance();
		if (Status == WorkerPoll::Failed)
		{
			return 1;
		}
		if (Status == WorkerPoll::Closed)
		{
			return Actors.RestoreCount == ExpectedRestores ? 0 : 1;
		}
	}
}

int PauseFixtureWorker()
{
	if (!CoopWorkerStdio::UseBinaryStreams())
	{
		return 1;
	}
	Frame Request;
	if (std::fread(Request.data(), 1, Request.size(), stdin) != Request.size() || (!DecodeCommand(Request) && !DecodeMapGameplayRequest(Request)))
	{
		return 1;
	}
	// Withhold the reply until the coordinator closes this lane's input.
	while (std::getchar() != EOF)
	{
	}
	return 0;
}

bool CheckWorkerIpcIsolation(const char* Executable)
{
	constexpr WorldIdentity World{71, 1};
	constexpr MapWorker PausedMap{0, 1}, ActiveMap{1, 1};
	constexpr TransferSubject Survivor{World, 1, 1};
	constexpr MapLease Lease{ActiveMap, 1};
	constexpr u32 Epoch = 19;
	constexpr u32 DeadlineMs = 3000;
	const char* PausedArguments[]{Executable, "--fixture-ipc-paused", nullptr};
	const char* ActiveArguments[]{Executable, "--fixture-ipc-active", nullptr};
	WorkerIpcPump Paused(PausedMap, PausedArguments);
	WorkerIpcPump Active(ActiveMap, ActiveArguments);
	const auto Snapshot = EncodeSurvivorSnapshot({});
	const WorkerCommand Activate{Survivor, 0, WorkerOperation::Activate, Lease, 0, 1};
	std::optional<WorkerIpcUpdate> Update;
	const auto AwaitActive = [&] {
		return Until(DeadlineMs, [&] { return (Update = Active.Poll()).has_value(); });
	};
	if (!Expect("a transfer reply reaches the lane that issued the activation",
		Paused.IsOpen() && Active.IsOpen() && Snapshot && Active.BeginExchange(Activate, DeadlineMs, *Snapshot) &&
		AwaitActive() && std::holds_alternative<WorkerExchange>(*Update)))
	{
		return false;
	}
	const auto Spawn = std::get<WorkerExchange>(*Update).Reply;
	if (!Expect("the active worker activates the expected life and returns its live body",
		Spawn.Command == Activate && Spawn.Accepted && Spawn.Body.has_value()))
	{
		return false;
	}
	const auto Body = *Spawn.Body;
	const GameplayRequest Bind{{Survivor, Lease, Body, Epoch, 1, GameplayOperation::BindInput}};
	if (!Expect("gameplay binds on the same lane after activation completes",
		Active.BeginGameplay(Bind, DeadlineMs) && AwaitActive() && std::holds_alternative<GameplayReply>(*Update) &&
		std::get<GameplayReply>(*Update).Accepted && std::get<GameplayReply>(*Update).Address == Bind.Address))
	{
		return false;
	}
	const WorkerCommand Prepare{{World, 2, 1}, 1, WorkerOperation::Prepare, {PausedMap, 2}, 1, 0};
	if (!Expect("the pending transfer occupies only its own worker's exchange slot",
		Paused.BeginExchange(Prepare, DeadlineMs) && Paused.Busy() && !Active.Busy() &&
		!Paused.BeginMapGameplay({World, PausedMap, 2}, {}, DeadlineMs) && !Paused.Poll() &&
		!Active.BeginMapGameplay({World, PausedMap, 2}, {}, DeadlineMs) && Active.IsOpen() && !Active.Busy()))
	{
		return false;
	}
	const MapGameplayKey Rejected{{World.ServerSession + 1, World.WorldEpoch}, ActiveMap, 1};
	if (!Expect("activation, input bind and rejected map requests do not create timing samples",
		Active.BeginMapGameplay(Rejected, {}, DeadlineMs) && AwaitActive() &&
		std::holds_alternative<MapGameplayReply>(*Update) && !std::get<MapGameplayReply>(*Update).Capture &&
		Active.MapGameplayTiming() == MapGameplayIpcTiming{} && Paused.MapGameplayTiming() == MapGameplayIpcTiming{}))
	{
		return false;
	}
	const auto Capture = [&](u32 Sequence, f32 PreviousPosition) {
		const MapGameplayKey Key{World, ActiveMap, Sequence + 1};
		const MapGameplayInput Input{{Survivor.Profile, Lease.Generation, Body}, Epoch, {Sequence, 0, 127, 0, 0, 0, 0}};
		Update.reset();
		const auto Before = Active.MapGameplayTiming();
		if (!Active.BeginMapGameplay(Key, xr_span(&Input, 1), DeadlineMs) || Active.MapGameplayTiming() != Before)
		{
			return std::optional<f32>{};
		}
		const auto Waiting = SDL_GetTicksNS();
		SDL_Delay(3);
		const auto Waited = SDL_GetTicksNS() - Waiting;
		if (Active.BeginMapGameplay(Key, {}, DeadlineMs) || !Until(DeadlineMs, [&] {
			(void)Paused.Poll();
			return (Update = Active.Poll()).has_value();
		}))
		{
			return std::optional<f32>{};
		}
		const auto After = Active.MapGameplayTiming();
		const auto Elapsed = After.TotalNs - Before.TotalNs;
		if (!Expect("each completed map capture adds one sample including time spent waiting for the reply poll",
			After.Samples == Before.Samples + 1 && After.TotalNs >= Before.TotalNs && Elapsed >= Waited &&
			After.MaxNs == std::max(Before.MaxNs, Elapsed) && !Active.Poll() && Active.MapGameplayTiming() == After))
		{
			return std::optional<f32>{};
		}
		const auto* Reply = std::get_if<MapGameplayReply>(&*Update);
		if (!Reply || Reply->Key != Key || !Reply->Capture || Reply->Capture->Count != 1 || Reply->Capture->StagedInputs != 1)
		{
			return std::optional<f32>{};
		}
		const auto& Sample = Reply->Capture->Actors().front();
		return Sample.Actor == Input.Actor && Sample.State.LastAppliedInput == Sequence && Sample.State.Position[2] > PreviousPosition
			? std::optional(Sample.State.Position[2]) : std::nullopt;
	};
	const auto First = Capture(1, 0.f);
	const auto Second = First ? Capture(2, *First) : std::nullopt;
	if (!Expect("another map applies successive inputs while the first worker's transfer reply is withheld",
		Second.has_value() && Paused.IsOpen() && Paused.Busy()))
	{
		return false;
	}
	std::optional<WorkerIpcUpdate> Fault;
	if (!Expect("the stalled worker reports one terminal IPC failure and clears its own busy slot",
		Until(5000, [&] { return (Fault = Paused.Poll()).has_value(); }) && std::holds_alternative<WorkerIpcFailure>(*Fault) &&
		!Paused.Busy() && !Paused.IsOpen() && !Paused.Poll() && !Paused.BeginExchange(Prepare, DeadlineMs)))
	{
		return false;
	}
	if (!Expect("the healthy map still applies input and publishes captures after the other lane fails",
		Active.IsOpen() && Capture(3, *Second).has_value() && Paused.Stop() == 0 &&
		Active.MapGameplayTiming().Samples == 3 && Paused.MapGameplayTiming() == MapGameplayIpcTiming{}))
	{
		return false;
	}
	if (!Expect("a capture with no player commands still measures the worker round trip",
		Active.BeginMapGameplay({World, ActiveMap, 5}, {}, DeadlineMs) && AwaitActive() &&
		std::holds_alternative<MapGameplayReply>(*Update) && std::get<MapGameplayReply>(*Update).Capture &&
		Active.Stop() == 0 && Active.MapGameplayTiming().Samples == 4))
	{
		return false;
	}

	WorkerIpcPump TimedOut(PausedMap, PausedArguments);
	return Expect("a map capture with no reply does not contribute timing samples",
		TimedOut.BeginMapGameplay({World, PausedMap, 1}, {}, 1000) && !TimedOut.Poll() && TimedOut.Busy() &&
		Until(DeadlineMs, [&] { return (Fault = TimedOut.Poll()).has_value(); }) &&
		std::holds_alternative<WorkerIpcFailure>(*Fault) && TimedOut.Stop() == 0 &&
		TimedOut.MapGameplayTiming() == MapGameplayIpcTiming{});
}

enum class PortalFailure { None, BeforeCommit, AfterCommit };

bool CheckPortalTravel(const Client& A, const Client& B, xr_string_view SourceMap, xr_string_view TargetMap, PortalFailure Failure)
{
	RenderedPeer Traveller(A), Staying(B);
	Traveller.ExpectedMap = Staying.ExpectedMap = SourceMap;
	if (!Expect("both survivors bind on the source before the portal contact",
		Traveller.Start({1}) && Until(3000, [&] { return Traveller.Pump() && Traveller.Ready(); }) &&
		Staying.Start({2}) && Until(3000, [&] { return Traveller.Pump() && Staying.Pump() && Staying.Ready(); }) &&
		Staying.Actors[0].Body == Traveller.Target.Body))
	{
		return false;
	}
	const auto OriginalConnection = A.Get().Connection;
	const auto OriginalTraveller = Traveller.Target;
	const auto OriginalStayer = Staying.Target;
	const auto SourceBarrier = Staying.ReadyBarrier;
	const auto SourceSpawns = Staying.Spawns;
	const auto SourceRetires = Staying.Retires;
	const auto TravellerBarrier = Traveller.ReadyBarrier;
	const auto StayerX = Staying.Actors[1].Position[0];
	const auto Tick = Staying.LastPoseTick;
	const auto StayerUnchanged = [&] {
		return Connected(B) && Staying.Ready() && Staying.Opens == 1 && Staying.Closes == 0 &&
			Staying.Baselines == 1 && Staying.Binds == 1 && Staying.ReadyBarrier == SourceBarrier && Staying.Target == OriginalStayer;
	};
	const auto Poll = [&] {
		return Connected(A) && A.Get().Connection == OriginalConnection && Traveller.Pump() && Staying.Pump();
	};
	const auto SatietyPreserved = [&] {
		const auto TravellerState = Traveller.OwnConditions();
		const auto StayingState = Staying.OwnConditions();
		return TravellerState && StayingState && TravellerState->Satiety == .375f && StayingState->Satiety == 1.f;
	};
	if (Failure == PortalFailure::BeforeCommit)
	{
		return Expect("a fenced traveller rolls back on the same connection while B keeps its source baseline",
			Traveller.Move(127) && Until(3000, [&] {
				return Poll() && Traveller.Ready() && Traveller.Opens == 2 && Staying.Actors[0].Body == Traveller.Target.Body &&
					SatietyPreserved();
			}) && Traveller.Closes == 1 && Traveller.Binds == 2 && Traveller.Baselines == 2 &&
			Traveller.Target.Lease.Worker == OriginalTraveller.Lease.Worker &&
			Traveller.Target.Lease.Generation > OriginalTraveller.Lease.Generation &&
			Traveller.Target.Body.LifeId == OriginalTraveller.Body.LifeId &&
			IsSequenceNewer(Traveller.Target.Peer.ConnectionEpoch, OriginalTraveller.Peer.ConnectionEpoch) &&
			StayerUnchanged() && Staying.Retires == SourceRetires + 1 && Staying.Spawns == SourceSpawns + 1 &&
			Staying.Move(127) && Until(3000, [&] { return Poll() && Staying.Actors[1].Position[0] > StayerX; }));
	}
	Traveller.ExpectedMap = TargetMap;
	Traveller.HoldMount = true;
	if (!Expect("the traveller waits for the destination mount while the other peer moves on its original baseline",
		Traveller.Move(127) && Until(3000, [&] {
			return Poll() && Traveller.HasPendingMap() && !Staying.Actors[0].Body.IsAssigned();
		}) && !Traveller.Ready() && Traveller.Opens == 1 && Staying.Retires == SourceRetires + 1 && Staying.Move(127) &&
		Until(3000, [&] { return Poll() && Staying.LastPoseTick > Tick && Staying.Actors[1].Position[0] > StayerX; }) &&
		StayerUnchanged()))
	{
		return false;
	}

	// Replay source input and readiness over the still-open connection.
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Replay = [&](EntityRef Body) {
		const UserCommand Command{10000, 0, 127, 0, 0, 0, 0};
		const auto Input = Wire::EncodePlayerInput({OriginalTraveller.Peer, 10000, Body}, xr_span(&Command, 1), {}, Bytes);
		if (!Input || !SendFrame(A, xr_span(Bytes).first(*Input), false))
		{
			return false;
		}
		const auto Ack = Wire::EncodeReadyAcknowledgement({OriginalTraveller.Peer, 10000, TravellerBarrier}, Bytes);
		return Ack && SendFrame(A, xr_span(Bytes).first(*Ack), true);
	};
	const auto Sent = Traveller.InputPackets;
	if (!Expect("source replays cannot bind controls for the destination",
		Replay(OriginalTraveller.Body) && Traveller.Move(127) && Poll() && Traveller.InputPackets == Sent &&
		Traveller.Binds == 1 && Traveller.HasPendingMap()))
	{
		return false;
	}
	Traveller.HoldMount = false;
	if (!Expect("the traveller binds on the destination and retrieves satiety using the same socket and life",
		Until(3000, [&] { return Poll() && Traveller.Ready() && SatietyPreserved(); }) &&
		Traveller.Opens == 2 && Traveller.Closes == 1 && Traveller.Baselines == 2 && Traveller.Binds == 2 &&
		IsSequenceNewer(Traveller.Target.Peer.ConnectionEpoch, OriginalTraveller.Peer.ConnectionEpoch) &&
		Traveller.Target.Body.LifeId == OriginalTraveller.Body.LifeId &&
		Traveller.Target.Lease.Worker == MapWorker{1, Failure == PortalFailure::AfterCommit ? 2u : 1u} &&
		Traveller.Target.Lease.Generation > OriginalTraveller.Lease.Generation &&
		!Traveller.Actors[1].Body.IsAssigned() && StayerUnchanged()))
	{
		return false;
	}
	const auto Destination = Traveller.Target;
	const auto DestinationTick = Traveller.LastPoseTick;
	if (!Expect("a newer serial from the old scope cannot move the destination actor after readiness",
		Replay(Destination.Body) && Until(3000, [&] { return Poll() && Traveller.LastPoseTick > DestinationTick + 2; }) &&
		Traveller.Actors[0].Position[0] == 0.f && Traveller.Ready()))
	{
		return false;
	}
	Traveller.ExpectedMap = SourceMap;
	return Expect("the traveller returns on the same connection and rejoins the stationary client's original baseline",
		Traveller.Move(127) && Until(3000, [&] {
			return Poll() && Traveller.Ready() && Traveller.Opens == 3 && Staying.Actors[0].Body == Traveller.Target.Body &&
				SatietyPreserved();
		}) && Traveller.Closes == 2 && Traveller.Baselines == 3 && Traveller.Binds == 3 &&
		IsSequenceNewer(Traveller.Target.Peer.ConnectionEpoch, Destination.Peer.ConnectionEpoch) &&
		Traveller.Target.Body.LifeId == OriginalTraveller.Body.LifeId && Traveller.Target.Lease.Worker == OriginalTraveller.Lease.Worker &&
		Traveller.Target.Lease.Generation > Destination.Lease.Generation && Traveller.Actors[1].Body == OriginalStayer.Body &&
		StayerUnchanged() && Staying.Retires == SourceRetires + 1 && Staying.Spawns == SourceSpawns + 1);
}

bool CheckExternal(const char* Coordinator, const char* Worker, const char* SourceMap, const char* TargetMap, const char* RunTime,
	u32 FirstGrantTimeout = 0, bool Playable = false, bool RenderedProtocol = false, std::optional<int> TargetExit = {}, const char* Portal = nullptr, const char* ReturnPortal = nullptr, PortalFailure Failure = PortalFailure::None, bool VerifyActions = false)
{
	std::vector<const char*> Args{Coordinator, "--listen", "127.0.0.1", "0", "--run-for-ms", RunTime};
	if (Playable)
	{
		Args.insert(Args.end(), {"--map-version", "1.0"});
		if (Failure != PortalFailure::None)
		{
			Args.push_back(Failure == PortalFailure::BeforeCommit ? "--checkpoint-rollback" : "--checkpoint-recovery");
		}
		if (Portal)
		{
			Args.insert(Args.end(), {"--portal", Portal});
		}
		if (ReturnPortal)
		{
			Args.insert(Args.end(), {"--portal", ReturnPortal});
		}
		Args.insert(Args.end(), {Worker, SourceMap});
		if (TargetMap)
		{
			Args.push_back(TargetMap);
		}
		Args.push_back(nullptr);
	}
	else
	{
		Args.insert(Args.end(), {Worker, SourceMap, TargetMap, nullptr});
	}
	const auto Release = [](SDL_Process* Process) {
		int Exit = 0;
		if (!SDL_WaitProcess(Process, false, &Exit))
		{
			(void)SDL_KillProcess(Process, true);
			(void)SDL_WaitProcess(Process, true, &Exit);
		}
		SDL_DestroyProcess(Process);
	};
	const std::unique_ptr<SDL_Process, decltype(Release)> Process(SDL_CreateProcess(Args.data(), true), Release);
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
		const auto Expected = TargetMap ? " workers=2" : " workers=1";
		auto Count = WorkerCount;
		if (Count.ends_with("\r"))
		{
			Count.remove_suffix(1);
		}
		return Count == Expected &&
			std::from_chars(Log.data() + Number, Log.data() + End, Port).ec == std::errc{};
	});
	if (!Expect("the standalone coordinator publishes the bound UDP port", Port != 0))
	{
		return false;
	}
	if (TargetExit)
	{
		const auto ExitMessage = "phase=worker-exited map=1 exit=" + std::to_string(*TargetExit) + " ";
		if (!Expect("the coordinator reports the second worker's exit before clients join", Until(3000, [&] {
			Read();
			return Log.find(ExitMessage) != std::string::npos;
		})))
		{
			return false;
		}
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
	if (Portal ? !CheckPortalTravel(A, B, SourceMap, TargetMap, Failure) :
		RenderedProtocol ? !CheckRenderedSessions(A, B, SourceMap) :
		Playable ? !CheckReplicationPeers(A, B, SourceMap, FirstGrantTimeout, VerifyActions) :
		FirstGrantTimeout && !CheckAdmissionPeers(A, B, FirstGrantTimeout))
	{
		return false;
	}
	A.Close();
	B.Close();
	int Exit = 0;
	const bool Stopped = Until(140000, [&] {
		Read();
		return SDL_WaitProcess(Process.get(), false, &Exit);
	});
	Read();
	if (!Expect("the standalone coordinator stops its workers and listener",
		Stopped && Exit == (TargetExit || Failure != PortalFailure::None ? 1 : 0) &&
		Log.find("COOP-003 coordinator phase=stopped") != std::string::npos))
	{
		return false;
	}
	if (Portal)
	{
		const auto HasTiming = [&](u32 Map, u32 Incarnation, bool Captures) {
			const auto Prefix = "phase=map-ipc map=" + std::to_string(Map) + " incarnation=" +
				std::to_string(Incarnation) + " samples=";
			const auto Record = Log.find(Prefix);
			if (Record == Log.npos || Log.find(Prefix, Record + Prefix.size()) != Log.npos)
			{
				return false;
			}
			const auto First = Log.data() + Record + Prefix.size();
			u64 Samples = 0;
			const auto Parsed = std::from_chars(First, Log.data() + Log.size(), Samples);
			return Parsed.ec == std::errc{} && (Samples != 0) == Captures;
		};
		if (!Expect("map IPC summaries belong to the original and replacement worker incarnations",
			HasTiming(0, 1, true) && HasTiming(1, 1, Failure == PortalFailure::None) &&
			(Failure != PortalFailure::AfterCommit || HasTiming(1, 2, true))))
		{
			return false;
		}
	}
	if (Failure == PortalFailure::None)
	{
		return true;
	}
	const auto Cut = Log.find(Failure == PortalFailure::BeforeCommit ?
		"phase=checkpoint-pre-commit profile=1" : "phase=checkpoint-post-commit profile=1");
	const auto Confirmed = Log.find("phase=worker-stop-confirmed map=1 incarnation=1");
	if (!Expect("the injected failure occurs before confirmed destination exit", Confirmed != std::string::npos && Cut < Confirmed))
	{
		return false;
	}
	if (Failure == PortalFailure::BeforeCommit)
	{
		return true;
	}
	const auto Replaced = Log.find("phase=worker-replaced map=1 incarnation=2");
	const auto Reassigned = Log.find("life=1 map=1 incarnation=2 lease=");
	return Expect("the committed destination is published only on the replacement worker after confirmed exit",
		Reassigned != std::string::npos && Confirmed < Replaced && Replaced < Reassigned &&
		Log.find("life=1 map=1 incarnation=1 lease=") == std::string::npos);
}
}

namespace CoopMapReplicationTests { bool Run(); }
namespace CoopDurableTransferTests { int Child(const char*); bool Run(const char*); }

int main(int Count, char** Args)
{
	if (Count == 3 && std::strcmp(Args[1], "--transfer-test-child") == 0)
	{
		return CoopDurableTransferTests::Child(Args[2]);
	}
	if (Count == 2 && std::strcmp(Args[1], "--replication-state") == 0)
	{
		return CoopMapReplicationTests::Run() ? 0 : 1;
	}
	if (Count == 2 && std::strcmp(Args[1], "--fixture-ipc-paused") == 0)
	{
		return PauseFixtureWorker();
	}
	if (Count == 2 && std::strcmp(Args[1], "--fixture-ipc-active") == 0)
	{
		return CheckFixtureWorker({1, 1}, true, 1);
	}
	if (Count == 2 && std::strcmp(Args[1], "--silent-worker") == 0)
	{
		SDL_Delay(30000);
		return 0;
	}
	if (Count > 1 && std::strcmp(Args[1], "-coop_worker_ipc") == 0)
	{
		if (Count != 9 || std::strcmp(Args[5], "-overlaypath") != 0)
		{
			return 1;
		}
		const xr_string_view Map = Args[8];
		const xr_string_view Index = Args[2];
		const xr_string_view Incarnation = Args[3];
		if (Index == "1" && Incarnation == "2" && Map == "server(portal_target/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")
		{
			return CoopDurableTransferTests::Child("replacement_lan");
		}
		if (Incarnation != "1")
		{
			return 1;
		}
		if (Index == "0" && Map == "server(portal_source/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")
		{
			return CoopDurableTransferTests::Child("source_lan");
		}
		if (Index == "1" && Map == "server(portal_target/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")
		{
			return CoopDurableTransferTests::Child("destination_lan");
		}
		if (Index == "1" && Map == "server(isolation_failure/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")
		{
			return 7;
		}
		if (Index == "0" && Map == "server(mp_atp/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")
		{
			const auto Fixture = ReadRenderedMutantFixture();
			return Fixture ? CheckFixtureWorker({0, 1}, true, 2, false, Fixture) : 1;
		}
		if (Index == "0" && Map == "server(stalker_source/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")
		{
			return CheckFixtureWorker({0, 1}, true, 2, true);
		}
		if (Index == "0" && Map == "server(replication_source/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")
		{
			return CheckFixtureWorker({0, 1}, true);
		}
		if ((Index == "0" && Map == "server(admission_source/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)") ||
			(Index == "1" && Map == "server(admission_target/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)"))
		{
			return CheckFixtureWorker({Index == "0" ? 0u : 1u, 1}, false, Index == "0" ? 2 : 0);
		}
		return ((Index == "0" && Map == "server(fixture_source/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)") ||
			(Index == "1" && Map == "server(fixture_target/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)")) &&
			std::getchar() == EOF ? 0 : 1;
	}
	if (!SDL_Init(0))
	{
		return 1;
	}
	const struct SdlGuard { ~SdlGuard() { SDL_Quit(); } } Sdl;
	if (Count == 2 && std::strcmp(Args[1], "--fixture-durable-transfers") == 0)
	{
		return CoopDurableTransferTests::Run(Args[0]) ? 0 : 1;
	}
	if (Count == 2 && std::strcmp(Args[1], "--fixture-worker-ipc-isolation") == 0)
	{
		return CheckWorkerIpcIsolation(Args[0]) ? 0 : 1;
	}
	if (Count == 6 && std::strcmp(Args[1], "--native") == 0)
	{
		return CheckExternal(Args[2], Args[3], Args[4], Args[5], "60000") ? 0 : 1;
	}
	if (Count == 5 && std::strcmp(Args[1], "--native-replication") == 0)
	{
		return CheckExternal(Args[2], Args[3], Args[4], nullptr, "120000", 90000, true) ? 0 : 1;
	}
	if (Count == 2 && std::strcmp(Args[1], "--fixture-rendered-replacement") == 0)
	{
		return CheckRenderedReplacementGns() ? 0 : 1;
	}
	if (Count == 3 && (std::strcmp(Args[1], "--fixture-portal-travel") == 0 ||
		std::strcmp(Args[1], "--fixture-portal-rollback") == 0 || std::strcmp(Args[1], "--fixture-portal-recovery") == 0))
	{
		const auto Failure = std::strcmp(Args[1], "--fixture-portal-recovery") == 0 ? PortalFailure::AfterCommit :
			std::strcmp(Args[1], "--fixture-portal-rollback") == 0 ? PortalFailure::BeforeCommit : PortalFailure::None;
		return CheckExternal(Args[2], Args[0], "portal_source", "portal_target", "8000", 3000, true, true, {},
			"portal_source:exit_to_swamps:portal_target:2", "portal_target:exit_to_cordon:portal_source:2",
			Failure) ? 0 : 1;
	}
	if (Count == 3 && std::strcmp(Args[1], "--fixture-failed-worker") == 0)
	{
		return CheckExternal(Args[2], Args[0], "replication_source", "isolation_failure", "8000", 3000, true, true, 7) ? 0 : 1;
	}
	if (Count == 3 && std::strcmp(Args[1], "--fixture-rendered-session") == 0)
	{
		return CheckExternal(Args[2], Args[0], StalkerFixtureMap, nullptr, "8000", 4000, true, true) ? 0 : 1;
	}
	if (Count == 3 && std::strcmp(Args[1], "--fixture-replication") == 0)
	{
		return CheckExternal(Args[2], Args[0], "replication_source", nullptr, "8000", 4000, true, false, {}, nullptr, nullptr,
			PortalFailure::None, true) ? 0 : 1;
	}
	if (Count == 6 && std::strcmp(Args[1], "--native-admission") == 0)
	{
		return CheckExternal(Args[2], Args[3], Args[4], Args[5], "120000", 90000) ? 0 : 1;
	}
	if (Count == 3 && std::strcmp(Args[1], "--fixture-admission") == 0)
	{
		return CheckExternal(Args[2], Args[0], "admission_source", "admission_target", "5000", 3000) ? 0 : 1;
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
