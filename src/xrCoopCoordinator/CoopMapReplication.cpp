#include "CoopMapReplication.h"
#include "ActionResultSend.h"
#include "CoopHealthMessage.h"
#include "CoopConditionMessage.h"
#include "CoopEquipmentMessage.h"
#include "BaselineSend.h"
#include "CatchUpDespawn.h"
#include "CatchUpEventQueue.h"
#include "CombatantBarrier.h"
#include "CommandReceiveWindow.h"
#include "PeerJoin.h"
#include "SerialSequence.h"
#include "ViewCueSend.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Multiplayer::Coop
{
namespace
{
constexpr u64 ReliableDeadlineMs = 8000;
constexpr u64 SnapshotAgeMs = 150;
constexpr std::size_t MembershipCapacity = 4 * MaxCombatants;
constexpr std::size_t MembershipFrameSize = MaxCatchUpSpawnFrameSize;
constexpr std::size_t MaxPeerNpcs = MaxCombatants - Ipc::MaxWorkerSurvivors;

const Wire::CombatantSnapshot* FindBody(xr_span<const Wire::CombatantSnapshot> Roster, EntityRef Body) noexcept
{
	const auto Found = std::ranges::find(Roster, Body, [](const Wire::CombatantSnapshot& Record) {
		return Wire::GetPublicCombatantState(Record).Body;
	});
	return Found == Roster.end() ? nullptr : &*Found;
}

std::optional<CatchUpCombatantChange> NpcDeathChange(const Wire::CombatantSnapshot& Snapshot) noexcept
{
	if (const auto* Stalker = std::get_if<Wire::StalkerCombatantSnapshot>(&Snapshot); Stalker && Stalker->IsDead())
	{
		return CatchUpCombatantChange::StalkerDeath;
	}
	if (const auto* Mutant = std::get_if<Wire::MutantCombatantSnapshot>(&Snapshot); Mutant && Mutant->IsDead())
	{
		return CatchUpCombatantChange::MutantDeath;
	}
	return {};
}

// One map-worker binding owns the queue of retries and the result handoff.
class ActionRelay
{
public:
	void Stage(xr_span<const InputAction> Records) noexcept
	{
		for (const InputAction& Record : Records)
		{
			if (Count == Actions.size())
			{
				break;
			}
			const auto Queued = xr_span(Actions).first(Count);
			if (std::ranges::find(Queued, Record.Id, &InputAction::Id) == Queued.end())
			{
				Actions[Count++] = Record;
			}
		}
	}

	std::size_t Take(Ipc::MapActor Actor, u32 Epoch, xr_span<Ipc::MapActionInput> Output) noexcept
	{
		const auto Size = std::min(Output.size(), Count);
		if (!Size)
		{
			return 0;
		}
		for (std::size_t Index = 0; Index < Size; ++Index)
		{
			Output[Index] = {Actor, Epoch, Actions[Index]};
		}
		std::ranges::move(xr_span(Actions).subspan(Size, Count - Size), Actions.begin());
		Count -= Size;
		return Size;
	}

	bool Observe(const std::optional<ActionResultSubmission>& Head) noexcept
	{
		if (Pending)
		{
			// Until transport acceptance and a receipt, the worker still owes this exact head.
			return Pending == Head;
		}
		if (Head && Delivered && Head->DemandId <= Delivered->DemandId)
		{
			ReceiptPending = Head == Delivered;
			return ReceiptPending;
		}
		Pending = Head;
		ReceiptPending = false;
		return true;
	}

	[[nodiscard]] std::optional<ActionResultSubmission> PeekSubmission() const noexcept { return Pending; }

	bool ConfirmSubmission(const ActionResultSubmission& Accepted) noexcept
	{
		if (Pending != Accepted)
		{
			return false;
		}
		Delivered = Accepted;
		Pending.reset();
		ReceiptPending = true;
		return true;
	}

	[[nodiscard]] std::optional<u64> Receipt() const noexcept
	{
		return ReceiptPending ? std::optional(Delivered->DemandId) : std::nullopt;
	}

private:
	xr_array<InputAction, MaxInputActions> Actions{};
	std::size_t Count = 0;
	std::optional<ActionResultSubmission> Pending;
	std::optional<ActionResultSubmission> Delivered;
	bool ReceiptPending = false;
};

PeerJoin::Clock::time_point At(u64 Now) noexcept
{
	return PeerJoin::Clock::time_point(std::chrono::milliseconds(Now));
}

std::optional<Wire::HumanCombatantSnapshot> ToPublic(const Ipc::MapActorSample& Sample) noexcept
{
	const auto& Actor = Sample.Actor;
	const auto& Pose = Sample.State;
	const auto Finite = [](f32 Value) { return std::isfinite(Value); };
	if (!IsCoopSurvivorProfile(Actor.Profile) || !Actor.LeaseGeneration ||
		!Actor.Body.IsAssigned() || !Finite(Pose.Yaw) || !Finite(Pose.Pitch) ||
		!std::ranges::all_of(Pose.Position, Finite) || !std::ranges::all_of(Pose.Velocity, Finite))
	{
		return {};
	}
	constexpr f32 FullTurn = 2.f * std::numbers::pi_v<f32>;
	constexpr f32 AngleUnits = 65536.f / FullTurn;
	const auto Heading = static_cast<u16>(std::lround(std::fmod(Pose.Yaw, FullTurn) * AngleUnits));
	const auto Pitch = static_cast<s16>(std::lround(std::clamp(Pose.Pitch, -.25f * FullTurn, .25f * FullTurn) * AngleUnits));
	const u32 WeaponProfile = Pose.Alive ? Pose.WeaponProfileId : 0;
	return Wire::HumanCombatantSnapshot{{{static_cast<u32>(Actor.Profile)}, Actor.Body, CoopSurvivorBodyProfile,
		Pose.Position, Pose.Velocity, Heading, Heading, Pitch, Wire::SnapshotStance::Standing, 0, WeaponProfile,
		Wire::SnapshotWeaponAction::Idle, 0, 0}};
}
}

const MapReplicationSession::MapImage::OwnerState* MapReplicationSession::MapImage::FindSurvivor(const Ipc::MapActor& Actor) const noexcept
{
	const auto Active = Owners();
	const auto Found = std::ranges::find(Active, Actor, &OwnerState::Actor);
	return Found == Active.end() ? nullptr : &*Found;
}

const Wire::CombatantSnapshot* MapReplicationSession::MapImage::FindPublic(EntityRef Body) const noexcept
{
	return FindBody(Roster(), Body);
}

struct MapReplicationSession::Peer
{
	Peer(TransportPeer Connection, const LanMapAssignment& Assignment, u64 Now) noexcept
		: Connection(Connection), Identity(Assignment.Peer()), Subject(Assignment.Grant.Survivor),
		  Lease(Assignment.Grant.Lease), Body(Assignment.Body), Join(Identity, At(Now)),
		  Control(ControlSlots, ControlSlots.size() * Wire::MaxMessageSize, ReliableDeadlineMs),
		  ActionSender(Identity, Body, ReliableDeadlineMs), Cues(Identity, Body, SnapshotAgeMs), Snapshots(Identity, SnapshotAgeMs)
	{
	}

	[[nodiscard]] Ipc::MapActor Actor() const noexcept { return {Subject.Profile, Lease.Generation, Body}; }

	bool QueueAssignment(const LanMapAssignment& Assignment, u64 Now) noexcept
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = EncodeLanMapAssignment(Assignment, Bytes);
		return Size && Control.Enqueue(xr_span(Bytes).first(*Size), Now) == ReliableEnqueueResult::Queued;
	}

	bool SelectBaseline(u32 Tick, u32 Id, u64 Now) noexcept
	{
		const BaselineBoundary Boundary{Id, Tick, static_cast<u32>(EventId)};
		const auto Manifest = EncodeCombatantBaseline(Boundary, Roster(), BaselineBytes);
		if (!Manifest || !Join.SelectBaseline(Identity, Boundary, At(Now)))
		{
			return false;
		}
		Baseline.emplace(Identity, *Manifest, xr_span(BaselineBytes).first(Manifest->ByteCount), Now + ReliableDeadlineMs);
		Events.emplace(Identity, Boundary, EventLengths, EventBytes);
		BaselineId = Id;
		return true;
	}

	xr_span<const Wire::CombatantSnapshot> Roster() const noexcept
	{
		return xr_span(Visible).first(VisibleCount);
	}

	void UpdateView(const MapImage& Image, const CoopNpcRegistry& Npcs) noexcept
	{
		const auto* Origin = Image.FindPublic(Body);
		if (!Origin)
		{
			return;
		}
		xr_array<Wire::CombatantSnapshot, MaxCombatants> Next;
		const auto Humans = Image.Roster();
		std::ranges::copy(Humans, Next.begin());
		const auto Count = Humans.size() + Npcs.SelectNearby(Wire::GetPublicCombatantState(*Origin).Position,
			xr_span(Next).subspan(Humans.size(), MaxPeerNpcs));
		const auto Selected = xr_span(Next).first(Count);

		if (Events)
		{
			for (const auto& Old : Roster())
			{
				const auto& State = Wire::GetPublicCombatantState(Old);
				const auto* CurrentNpc = std::holds_alternative<Wire::HumanCombatantSnapshot>(Old) ? nullptr : Npcs.Find(State.Body);
				const auto Death = CurrentNpc ? NpcDeathChange(*CurrentNpc) : std::nullopt;
				if (Death && !NpcDeathChange(Old))
				{
					QueueCombatant(*CurrentNpc, Image.Tick, *Death);
				}
				if (!FindBody(Selected, State.Body))
				{
					QueueRemoval(State, Image.Tick, CurrentNpc != nullptr);
				}
			}
			for (const auto& Record : Selected)
			{
				if (!FindBody(Roster(), Wire::GetPublicCombatantState(Record).Body))
				{
					QueueCombatant(Record, Image.Tick, CatchUpCombatantChange::Spawn);
				}
			}
		}

		std::ranges::copy(Selected, Visible.begin());
		VisibleCount = Count;
	}

	template <class Encoder>
	void QueueEvent(Encoder Encode) noexcept
	{
		if (Closing)
		{
			return;
		}
		const u64 Event = ++EventId;
		const u32 Sequence = static_cast<u32>(Event);
		xr_array<u8, MembershipFrameSize> Bytes;
		const auto Size = Encode(Sequence, Event, xr_span(Bytes));
		if (!Size || !Events->Append({Identity, BaselineId, Sequence, xr_span(Bytes).first(*Size)}))
		{
			Closing = true;
		}
	}

	void QueueCombatant(const Wire::CombatantSnapshot& Snapshot, u32 Tick, CatchUpCombatantChange Change) noexcept
	{
		QueueEvent([&](u32 Sequence, u64 Event, xr_span<u8> Bytes) {
			return EncodeCatchUpCombatant({Identity, 0, BaselineId, Sequence, Event, Tick, Snapshot, Change}, Bytes);
		});
	}

	void QueueRemoval(const Wire::PublicCombatantState& State, u32 Tick, bool VisibilityOnly) noexcept
	{
		QueueEvent([&](u32 Sequence, u64 Event, xr_span<u8> Bytes) {
			return Wire::EncodeCatchUpRemoval({Identity, 0, BaselineId, Sequence, Event, Tick,
				State.Participant, State.Body, VisibilityOnly}, Bytes);
		});
	}

	void Receive(xr_span<const u8> Packet, u64 Now) noexcept
	{
		const auto Envelope = Wire::DecodeEnvelope(Packet);
		if (!Envelope || Closing)
		{
			return;
		}
		switch (Envelope->Header.Type)
		{
		case Wire::MessageType::ClientMapLoaded:
			if (const auto Loaded = Wire::DecodeClientMapLoaded(Packet))
			{
				(void)Join.ConfirmLoaded(Loaded->Identity, At(Now));
			}
			break;
		case Wire::MessageType::ReadyAcknowledgement:
			if (const auto Ready = Wire::DecodeReadyAcknowledgement(Packet); Ready && BarrierSent &&
				Join.AcknowledgeBarrier(Ready->Identity, Ready->Barrier, At(Now)))
			{
				BindDeadline = Now + ReliableDeadlineMs;
			}
			break;
		case Wire::MessageType::PlayerInput:
			ReceiveInput(Packet);
			break;
		default:
			break;
		}
	}

	void ReceiveInput(xr_span<const u8> Packet) noexcept
	{
		if (!InputWindow)
		{
			return;
		}
		const auto Input = Wire::PlayerInput::Decode(Packet);
		if (!Input || Input->GetHeader().Identity != Identity || Input->GetHeader().Body != Body)
		{
			return;
		}
		// Forward retries independently of the held command window.
		Actions.Stage(Input->GetRecords().GetActions());
		// Held input can skip missing serials. An unreliable burst must not strand the receive window.
		const UserCommand* Latest = nullptr;
		for (const auto& Command : Input->GetRecords().GetCommands())
		{
			if (IsSequenceCurrentOrNewer(Command.Sequence, NextCommand) &&
				(!Latest || IsSequenceNewer(Command.Sequence, Latest->Sequence)))
			{
				Latest = &Command;
			}
		}
		if (!Latest || !InputWindow->Advance(Latest->Sequence, 0))
		{
			return;
		}
		const auto Accepted = InputWindow->Accept(*Input);
		if (Accepted && !Accepted->GetCommands().empty())
		{
			PendingInput = *Latest;
			NextCommand = Latest->Sequence + 1u;
			(void)InputWindow->Advance(NextCommand, 0);
		}
	}

	bool SelectBarrier(const MapImage& Image, u32 Watermark, u64 Now) noexcept
	{
		const JoinBarrier Selected{BaselineId, BaselineId, Image.Tick, Watermark};
		const auto Manifest = EncodeCombatantBaseline({BaselineId, Image.Tick, Watermark}, Roster(), BarrierBytes);
		if (!Manifest || !Join.DeclareBarrier(Identity, Selected, At(Now)))
		{
			return false;
		}
		Barrier = Selected;
		BarrierManifest = *Manifest;
		return true;
	}

	bool SubmitBarrier(IMapReplicationTransport& Network) noexcept
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		std::expected<std::size_t, Wire::BoundMessageError> Size;
		if (!BarrierPart)
		{
			Size = Wire::EncodeServerJoinBarrier({Identity, NextSequence, *Barrier}, Bytes);
		}
		else
		{
			const auto Index = static_cast<u16>(BarrierPart - 1);
			const std::size_t Offset = Index * Wire::MaxBaselineChunkBytes;
			const std::size_t Count = std::min<std::size_t>(Wire::MaxBaselineChunkBytes, BarrierManifest.ByteCount - Offset);
			Size = Wire::EncodeCombatantBarrierChunk({Identity, NextSequence, *Barrier, BarrierManifest.ByteCount,
				BarrierManifest.RecordCount, Index, xr_span(BarrierBytes).subspan(Offset, Count)}, Bytes);
		}
		if (!Size)
		{
			return false;
		}
		const auto Sent = Network.SendReliable(Connection, xr_span(Bytes).first(*Size));
		if (Sent == ReliableSendAttempt::Accepted)
		{
			++NextSequence;
			++BarrierPart;
			BarrierSent = BarrierPart > std::max<u16>(1, BarrierManifest.ChunkCount);
		}
		return Sent != ReliableSendAttempt::Failed;
	}

	bool SubmitEvents(IMapReplicationTransport& Network, u64 Now) noexcept
	{
		if (!EventWaitSince)
		{
			EventWaitSince = Now;
		}
		xr_array<u8, MembershipFrameSize> Bytes;
		const auto Next = Events->Peek(Bytes);
		if (!Next || Now - *EventWaitSince >= ReliableDeadlineMs)
		{
			return false;
		}
		const auto Frame = Wire::DecodeEnvelope(Next->Bytes);
		if (!Frame)
		{
			return false;
		}
		auto Header = Frame->Header;
		Header.MessageSequence = NextSequence;
		const auto Size = Wire::EncodeEnvelope(Header, Frame->Payload, Bytes);
		if (!Size)
		{
			return false;
		}
		const auto Sent = Network.SendReliable(Connection, xr_span(Bytes).first(*Size));
		if (Sent == ReliableSendAttempt::Accepted)
		{
			++NextSequence;
			EventWaitSince.reset();
			return Events->CommitSend(*Next).has_value();
		}
		return Sent != ReliableSendAttempt::Failed;
	}

	bool SubmitReady(IMapReplicationTransport& Network) noexcept
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = EncodeCoopControlReady({Identity, NextSequence, *Barrier}, Bytes);
		if (!Size)
		{
			return false;
		}
		const auto Sent = Network.SendReliable(Connection, xr_span(Bytes).first(*Size));
		if (Sent == ReliableSendAttempt::Accepted)
		{
			++NextSequence;
			InputWindow.emplace(Identity, Body, 0, 0);
			BindDeadline.reset();
		}
		return Sent != ReliableSendAttempt::Failed;
	}

	bool SubmitOwnerState(IMapReplicationTransport& Network, const MapImage& Image) noexcept
	{
		if (LastOwnerStateTick == Image.Tick)
		{
			return true;
		}
		const auto* Owner = Image.FindSurvivor(Actor());
		if (!Owner)
		{
			return true;
		}

		LastOwnerStateTick = Image.Tick;
		const auto& State = *Owner;
		const auto Send = [&](auto Encode, const auto& Value) {
			xr_array<u8, Wire::CoopPlayerEquipmentFrameSize> Bytes;
			const auto Size = Encode({Identity, NextSequence, Body, Image.Tick, Value}, Bytes);
			if (!Size)
			{
				return false;
			}
			const auto Sent = Network.SendSnapshot(Connection, xr_span(Bytes).first(*Size));
			if (Sent == SnapshotSendAttempt::Accepted)
			{
				++NextSequence;
			}
			return Sent != SnapshotSendAttempt::Failed;
		};
		return (!State.Health || Send(Wire::EncodeCoopPlayerHealth, *State.Health)) &&
			(!State.Conditions || Send(Wire::EncodeCoopPlayerConditions, *State.Conditions)) &&
			(!State.Equipment || Send(Wire::EncodeCoopPlayerEquipment, *State.Equipment));
	}

	bool SubmitOwnerInventory(IMapReplicationTransport& Network, const MapImage& Image) noexcept
	{
		if (!Image.Contains(Actor()))
		{
			InventoryOffset.reset();
			Inventory.reset();
			return true;
		}
		if (!InventoryOffset)
		{
			return true;
		}
		const u16 Total = static_cast<u16>(Inventory->Items.size());
		const u16 Count = std::min<u16>(static_cast<u16>(Total - *InventoryOffset), Wire::OwnerInventoryPageCapacity);
		Wire::OwnerInventoryPage Page{Identity, NextSequence, Body, Inventory->Revision, Total, *InventoryOffset};
		std::ranges::copy(xr_span(Inventory->Items).subspan(*InventoryOffset, Count), Page.Records.begin());
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Wire::EncodeOwnerInventoryPage(Page, Bytes);
		if (!Size)
		{
			return false;
		}
		const auto Sent = Network.SendReliable(Connection, xr_span(Bytes).first(*Size));
		if (Sent == ReliableSendAttempt::Accepted)
		{
			++NextSequence;
			*InventoryOffset += Count;
			if (*InventoryOffset == Total)
			{
				InventoryOffset.reset();
			}
		}
		return Sent != ReliableSendAttempt::Failed;
	}

	bool SubmitSnapshots(IMapReplicationTransport& Network, const MapImage& Image, u32 Watermark, u64 Now) noexcept
	{
		if (IsSequenceNewer(Image.Tick, LastSnapshot.value_or(Barrier->SnapshotTick)))
		{
			const auto Count = Snapshots.Stage({Identity, NextSequence, Image.Tick, Image.Tick, Now, Watermark}, Roster(), Now);
			if (!Count)
			{
				return false;
			}
			NextSequence += static_cast<u32>(*Count);
			LastSnapshot = Image.Tick;
		}
		return Snapshots.SubmitNext(Now, [&](xr_span<const u8> Bytes) noexcept {
			return Network.SendSnapshot(Connection, Bytes);
		}) != SnapshotSendResult::CloseRequired;
	}

	bool Pump(IMapReplicationTransport& Network, const MapImage* Image, u64 Now) noexcept
	{
		if (Closing || Join.Expire(At(Now)) || Join.GetState() == PeerJoinState::Closing || (BindDeadline && Now >= *BindDeadline))
		{
			return false;
		}
		const auto Send = [&](xr_span<const u8> Bytes) noexcept { return Network.SendReliable(Connection, Bytes); };
		const auto Submitted = Control.SubmitNext(Now, Send);
		if (Submitted != ReliableSendResult::Empty)
		{
			return Submitted != ReliableSendResult::CloseRequired;
		}
		if (!Baseline || !Image)
		{
			return true;
		}
		if (!Baseline->IsComplete())
		{
			const auto Status = Baseline->SubmitNext(Control, NextSequence, Now, Send);
			return Status == BaselineSendResult::Submitted || Status == BaselineSendResult::Deferred;
		}
		if (Barrier && !BarrierSent)
		{
			return SubmitBarrier(Network);
		}
		if (BarrierSent && Join.GetState() == PeerJoinState::Synchronizing)
		{
			return true; // Keep events newer than the barrier behind its acknowledgement.
		}
		if (WorkerBound && !InputWindow)
		{
			return SubmitReady(Network);
		}
		if (Events->GetSubmittedWatermark() != Events->GetObservedWatermark())
		{
			return SubmitEvents(Network, Now);
		}
		if (!Barrier)
		{
			return SelectBarrier(*Image, Events->GetSubmittedWatermark(), Now) && SubmitBarrier(Network);
		}
		if (!InputWindow)
		{
			return true;
		}
		const auto Sent = ActionSender.SubmitNext(Actions, Control, NextSequence, Now, Send);
		if (Sent != ActionResultSendStatus::Idle && Sent != ActionResultSendStatus::Deferred && Sent != ActionResultSendStatus::Submitted)
		{
			return false;
		}
		const auto Felt = Cues.SubmitNext(NextSequence, Now, [&](xr_span<const u8> Bytes) noexcept {
			return Network.SendSnapshot(Connection, Bytes);
		});
		if (Felt == SnapshotSendResult::CloseRequired)
		{
			return false;
		}
		return SubmitOwnerState(Network, *Image) && SubmitSnapshots(Network, *Image, Events->GetSubmittedWatermark(), Now) &&
			SubmitOwnerInventory(Network, *Image);
	}

	std::optional<Ipc::GameplayAddress> InventoryRead;
	std::optional<OwnerInventoryRevision> Inventory;
	std::optional<u16> InventoryOffset;

	TransportPeer Connection;
	JoinIdentity Identity;
	TransferSubject Subject;
	MapLease Lease;
	EntityRef Body;
	PeerJoin Join;
	xr_array<ReliableSendQueue::Slot, 4> ControlSlots;
	ReliableSendQueue Control;
	xr_array<u8, MaxCombatantBaselineBytes> BaselineBytes;
	xr_array<u8, MaxCombatantBaselineBytes> BarrierBytes;
	xr_array<u16, MembershipCapacity> EventLengths;
	xr_array<u8, MembershipCapacity * MembershipFrameSize> EventBytes;
	std::optional<BaselineSend> Baseline;
	std::optional<CatchUpEventQueue> Events;
	std::optional<u64> EventWaitSince;
	std::optional<JoinBarrier> Barrier;
	Wire::BaselineManifest BarrierManifest{};
	u16 BarrierPart = 0;
	bool BarrierSent = false;
	std::optional<u64> BindDeadline;
	std::optional<Ipc::GameplayAddress> Binding;
	bool WorkerBound = false;
	bool Closing = false;
	std::optional<CommandReceiveWindow> InputWindow;
	std::optional<UserCommand> PendingInput;
	ActionRelay Actions;
	ActionResultSend ActionSender;
	ViewCueSend Cues;
	SnapshotSendQueue Snapshots;
	xr_array<Wire::CombatantSnapshot, MaxCombatants> Visible{};
	std::size_t VisibleCount = 0;
	u64 EventId = 0;
	std::optional<u32> LastSnapshot;
	std::optional<u32> LastOwnerStateTick;
	u32 BaselineId = 0;
	u32 NextSequence = 1;
	u32 NextCommand = 0;
};

MapReplicationSession::MapReplicationSession(WorldIdentity World, MapWorker Worker, xr_string_view Map, xr_string_view Version) noexcept
	: World(World), Worker(Worker), Map(Map), Version(Version)
{
}

MapReplicationSession::~MapReplicationSession() = default;

MapReplicationSession::Peer* MapReplicationSession::Find(TransportPeer Connection) noexcept
{
	const auto Slot = std::ranges::find_if(Peers, [&](const auto& Entry) { return Entry && Entry->Connection == Connection; });
	return Slot == Peers.end() ? nullptr : Slot->get();
}

bool MapReplicationSession::Admit(TransportPeer Connection, const LanGrant& Grant, EntityRef Body, u64 Now) noexcept
{
	if (!Connection.Handle || !Connection.Generation || !Grant.ConnectionEpoch || Grant.Survivor.World != World ||
		Grant.Lease.Worker != Worker || !IsCoopSurvivorProfile(Grant.Survivor.Profile) || !Body.IsAssigned() || Body.LifeId != Grant.Survivor.Life)
	{
		return false;
	}
	const LanMapAssignment Assignment{Grant, Body, Map, Version};
	if (auto* Entry = Find(Connection))
	{
		if (Entry->Subject != Grant.Survivor || Entry->Lease != Grant.Lease || Entry->Body != Body ||
			Entry->Identity != Assignment.Peer() || Entry->Closing)
		{
			return false;
		}
		return Entry->QueueAssignment(Assignment, Now);
	}
	if (std::ranges::any_of(Peers, [&](const auto& Entry) {
		return Entry && (Entry->Subject == Grant.Survivor || Entry->Body == Body);
	}))
	{
		return false;
	}
	const auto Slot = std::ranges::find_if(Peers, [](const auto& Entry) { return !Entry; });
	if (Slot == Peers.end())
	{
		return false;
	}
	try
	{
		auto Entry = std::make_unique<Peer>(Connection, Assignment, Now);
		if (!Entry->QueueAssignment(Assignment, Now))
		{
			return false;
		}
		*Slot = std::move(Entry);
		return true;
	}
	catch (...)
	{
		return false;
	}
}

void MapReplicationSession::Disconnect(TransportPeer Connection) noexcept
{
	for (auto& Entry : Peers)
	{
		if (Entry && Entry->Connection == Connection)
		{
			Entry.reset();
			return;
		}
	}
}

void MapReplicationSession::ClosePeers(IMapReplicationTransport& Network) noexcept
{
	for (auto& Entry : Peers)
	{
		if (Entry)
		{
			const auto Connection = Entry->Connection;
			Entry.reset();
			Network.ClosePeer(Connection);
		}
	}
}

void MapReplicationSession::Receive(TransportPeer Connection, xr_span<const u8> Packet, u64 Now) noexcept
{
	if (auto* Entry = Find(Connection))
	{
		Entry->Receive(Packet, Now);
	}
}

bool MapReplicationSession::Publish(const Ipc::MapGameplayReply& Reply, u64 Now) noexcept
{
	if (Reply.Key.World != World || Reply.Key.Worker != Worker || !Reply.Capture ||
		Reply.Capture->Count > Ipc::MaxWorkerSurvivors ||
		!Ipc::FitsWorkerNpcRoster(Reply.Capture->StalkerCount, Reply.Capture->MutantCount) ||
		(Image && !IsSequenceNewer(Reply.Capture->Tick, Image->Tick)))
	{
		return false;
	}
	const auto& Capture = *Reply.Capture;
	MapImage Next{Capture.Tick};
	for (std::size_t Index = 0; Index < Capture.Count; ++Index)
	{
		const auto& Sample = Capture.Roster[Index];
		const auto Record = ToPublic(Sample);
		const bool ConflictingLease = Image && std::ranges::any_of(Image->Owners(), [&](const MapImage::OwnerState& Owner) {
			return Owner.Actor.Body == Sample.Actor.Body && Owner.Actor != Sample.Actor;
		});
		if (!Record || Sample.State.Tick != Next.Tick || ConflictingLease ||
			(Sample.State.Health && !IsValidHealth(*Sample.State.Health)) ||
			(Sample.State.Conditions && !Sample.State.Conditions->IsValid()) ||
			(Sample.State.Equipment && !Sample.State.Equipment->IsValidFor(Sample.Actor.Body)) ||
			Wire::HasCombatantIdentityConflict(Record->State, Next.Roster()) || Npcs.Find(Sample.Actor.Body))
		{
			return false;
		}
		Next.Survivors[Index] = {Sample.Actor, Sample.State.Health, Sample.State.Conditions, Sample.State.Equipment};
		Next.Records[Next.SurvivorCount++] = *Record;
	}
	const auto ReusesSurvivorBirth = [this](const auto& Npc) { return Image->FindPublic(Npc.State.Body) != nullptr; };
	const bool ChangedKind = Image && (std::ranges::any_of(Capture.Stalkers(), ReusesSurvivorBirth) ||
		std::ranges::any_of(Capture.Mutants(), ReusesSurvivorBirth));
	if (ChangedKind || !Npcs.Commit(Capture.Stalkers(), Capture.Mutants(), Next.Roster()))
	{
		return false;
	}
	Image = std::move(Next);
	const auto Actors = Capture.Actors();
	for (const auto& Entry : Peers)
	{
		if (!Entry || Entry->Closing)
		{
			continue;
		}
		const auto Actor = std::ranges::find(Actors, Entry->Actor(), &Ipc::MapActorSample::Actor);
		if (Actor == Actors.end())
		{
			Entry->Closing = true;
			continue;
		}
		if (Entry->InputWindow)
		{
			const auto& Head = Actor->ActionResult;
			if (!Head || (Head->Body == Entry->Body && Head->ConnectionEpoch == Entry->Identity.ConnectionEpoch))
			{
				Entry->Closing = !Entry->Actions.Observe(Head);
			}
			Entry->Cues.Stage(Actor->Cues, Now);
		}
		if (Entry->Closing || (!Entry->Baseline && Entry->Join.GetState() != PeerJoinState::Synchronizing))
		{
			continue;
		}
		Entry->UpdateView(*Image, Npcs);
		if (!Entry->Baseline)
		{
			if (++LastBaseline == 0)
			{
				++LastBaseline;
			}
			Entry->Closing = !Entry->SelectBaseline(Image->Tick, LastBaseline, Now);
		}
	}
	return true;
}

void MapReplicationSession::Pump(IMapReplicationTransport& Network, u64 Now) noexcept
{
	for (auto& Entry : Peers)
	{
		if (Entry && !Entry->Pump(Network, Image ? &*Image : nullptr, Now))
		{
			const auto Connection = Entry->Connection;
			Entry.reset();
			Network.ClosePeer(Connection);
		}
	}
}

bool MapReplicationSession::HasPeers() const noexcept
{
	return std::ranges::any_of(Peers, [](const auto& Entry) { return Entry && !Entry->Closing; });
}

bool MapReplicationSession::CanTravel(const Ipc::MapActor& Actor) const noexcept
{
	return std::ranges::any_of(Peers, [&](const auto& Entry) {
		return Entry && !Entry->Closing && Entry->InputWindow && Entry->Actor() == Actor;
	});
}

std::optional<Ipc::GameplayRequest> MapReplicationSession::BeginInputBind(u32 RequestId) noexcept
{
	if (!RequestId)
	{
		return {};
	}
	for (const auto& Entry : Peers)
	{
		if (Entry && !Entry->Closing && Entry->BindDeadline && !Entry->Binding && !Entry->WorkerBound)
		{
			Entry->Binding = Ipc::GameplayAddress{Entry->Subject, Entry->Lease, Entry->Body, Entry->Identity.ConnectionEpoch,
				RequestId, Ipc::GameplayOperation::BindInput};
			return Ipc::GameplayRequest{*Entry->Binding};
		}
	}
	return {};
}

void MapReplicationSession::CompleteInputBind(const Ipc::GameplayReply& Reply) noexcept
{
	for (const auto& Entry : Peers)
	{
		if (Entry && Entry->Binding == Reply.Address)
		{
			Entry->Binding.reset();
			Entry->WorkerBound = Reply.Accepted;
			Entry->Closing |= !Reply.Accepted;
			return;
		}
	}
}

std::optional<Ipc::GameplayRequest> MapReplicationSession::BeginOwnerInventory(u32 RequestId, u64 Now) noexcept
{
	if (!RequestId || !Image || Now < NextInventoryRead)
	{
		return {};
	}
	for (std::size_t Index = 0; Index < Peers.size(); ++Index)
	{
		const auto& Entry = Peers[InventoryCursor];
		InventoryCursor = (InventoryCursor + 1) % Peers.size();
		if (Entry && !Entry->Closing && Entry->InputWindow && !Entry->InventoryOffset && !Entry->InventoryRead &&
			Image->Contains(Entry->Actor()))
		{
			Entry->InventoryRead = Ipc::GameplayAddress{Entry->Subject, Entry->Lease, Entry->Body,
				Entry->Identity.ConnectionEpoch, RequestId, Ipc::GameplayOperation::ReadInventory};
			NextInventoryRead = Now + 100;
			return Ipc::GameplayRequest{*Entry->InventoryRead};
		}
	}
	return {};
}

void MapReplicationSession::CompleteOwnerInventory(Ipc::GameplayReply&& Reply) noexcept
{
	for (const auto& Entry : Peers)
	{
		if (Entry && Entry->InventoryRead == Reply.Address)
		{
			Entry->InventoryRead.reset();
			if (!Entry->Closing && Image && Image->Contains(Entry->Actor()) && Reply.Accepted && Reply.Inventory &&
				(!Entry->Inventory || Entry->Inventory->Items != *Reply.Inventory))
			{
				Entry->Inventory.emplace(OwnerInventoryRevision{Reply.Address.RequestId, std::move(*Reply.Inventory)});
				Entry->InventoryOffset = 0;
			}
			return;
		}
	}
}

std::size_t MapReplicationSession::TakeInputs(xr_span<Ipc::MapGameplayInput> Output) noexcept
{
	std::size_t Count = 0;
	for (const auto& Entry : Peers)
	{
		if (Count == Output.size())
		{
			break;
		}
		if (Entry && !Entry->Closing && Entry->PendingInput)
		{
			Output[Count++] = {Entry->Actor(), Entry->Identity.ConnectionEpoch, *Entry->PendingInput};
			Entry->PendingInput.reset();
		}
	}
	return Count;
}

std::size_t MapReplicationSession::TakeActions(xr_span<Ipc::MapActionInput> Output) noexcept
{
	std::size_t Count = 0;
	for (const auto& Entry : Peers)
	{
		if (Count == Output.size())
		{
			break;
		}
		if (Entry && !Entry->Closing)
		{
			Count += Entry->Actions.Take(Entry->Actor(), Entry->Identity.ConnectionEpoch, Output.subspan(Count));
		}
	}
	return Count;
}

std::size_t MapReplicationSession::ActionReceipts(xr_span<Ipc::MapActionReceipt> Output) const noexcept
{
	std::size_t Count = 0;
	for (const auto& Entry : Peers)
	{
		if (Count == Output.size())
		{
			break;
		}
		if (Entry && !Entry->Closing)
		{
			if (const auto Demand = Entry->Actions.Receipt())
			{
				Output[Count++] = {Entry->Actor(), Entry->Identity.ConnectionEpoch, *Demand};
			}
		}
	}
	return Count;
}
}
