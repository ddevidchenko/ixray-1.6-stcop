#include "CoopLanAdmission.h"
#include "BoundMessage.h"
#include "WireEndian.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>

namespace Multiplayer::Coop
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr u64 InitialSnapshotReference = 1;

constexpr u32 NextMapEpoch(u32 Epoch) noexcept
{
	return Epoch == std::numeric_limits<u32>::max() ? 1u : Epoch + 1u;
}
}

namespace Detail
{
bool ValidGrant(const LanGrant& Grant) noexcept
{
	return Grant.Survivor.IsBound() && Grant.ConnectionEpoch && Grant.Lease.Worker.Incarnation && Grant.Lease.Generation;
}

void WriteGrant(const LanGrant& Grant, xr_span<u8, GrantPayloadSize> Bytes) noexcept
{
	WriteLittleEndian(Bytes.subspan<0, 8>(), Grant.Survivor.Profile);
	WriteLittleEndian(Bytes.subspan<8, 4>(), Grant.Survivor.Life);
	WriteLittleEndian(Bytes.subspan<12, 4>(), Grant.Lease.Worker.Map);
	WriteLittleEndian(Bytes.subspan<16, 8>(), Grant.Lease.Worker.Incarnation);
	WriteLittleEndian(Bytes.subspan<24, 8>(), Grant.Lease.Generation);
}

LanGrant ReadGrant(JoinIdentity Identity, u32 Sequence, xr_span<const u8, GrantPayloadSize> Payload) noexcept
{
	return {
		{{Identity.ServerSession, Identity.WorldEpoch},
			ReadLittleEndian<u64>(Payload.subspan<0, 8>()), ReadLittleEndian<u32>(Payload.subspan<8, 4>())},
		{{ReadLittleEndian<u32>(Payload.subspan<12, 4>()), ReadLittleEndian<u64>(Payload.subspan<16, 8>())},
			ReadLittleEndian<u64>(Payload.subspan<24, 8>())},
		Identity.ConnectionEpoch, Sequence
	};
}
}

std::optional<std::size_t> EncodeLanGrant(const LanGrant& Grant, xr_span<u8> Output) noexcept
{
	if (!Detail::ValidGrant(Grant))
	{
		return {};
	}
	xr_array<u8, Detail::GrantPayloadSize> Payload;
	Detail::WriteGrant(Grant, Payload);
	const auto& World = Grant.Survivor.World;
	const auto Size = Wire::Detail::EncodeBoundMessage(Wire::MessageType::CoopAdmissionGrant,
		{World.ServerSession, World.WorldEpoch, Grant.ConnectionEpoch}, Grant.MessageSequence, Payload, Output);
	return Size ? std::optional(*Size) : std::nullopt;
}

std::optional<LanGrant> DecodeLanGrant(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Wire::Detail::DecodeBoundMessage(Bytes, Wire::MessageType::CoopAdmissionGrant,
		Detail::GrantPayloadSize, Detail::GrantPayloadSize);
	if (!Frame)
	{
		return {};
	}
	const auto Grant = Detail::ReadGrant(Frame->Identity, Frame->MessageSequence, Frame->Payload.first<Detail::GrantPayloadSize>());
	return Detail::ValidGrant(Grant) ? std::optional(Grant) : std::nullopt;
}

LanAdmissions::LanAdmissions(WorldIdentity World, MapWorker InitialMap, Ipc::SnapshotPayload InitialSnapshot,
	std::filesystem::path JournalDirectory, Wire::CompatibilityId RequiredContent)
	: World(World), RequiredContent(RequiredContent), InitialMap(InitialMap), InitialSnapshot(std::move(InitialSnapshot)),
	  JournalDirectory(std::move(JournalDirectory))
{
}

LanAdmissions::Resident::Resident(LanJoinKey Key, TransportPeer Peer, u32 Sequence, TransferSubject Survivor,
	MapLease Lease, const Ipc::SnapshotPayload& InitialSnapshot, std::filesystem::path Journal)
	: Key(Key), Peer(Peer), Sequence(Sequence), MapEpoch(static_cast<u32>(Peer.Generation)),
	  Transfer(Survivor, Lease, InitialSnapshotReference, InitialSnapshot, std::move(Journal))
{
}

std::optional<LanReply> LanAdmissions::Receive(TransportPeer Peer, xr_span<const u8> Packet) noexcept
{
	const auto Hello = Wire::DecodeClientHello(Packet);
	if (!Hello || !Peer.Handle || !Peer.Generation || Peer.Generation > std::numeric_limits<u32>::max())
	{
		return {};
	}
	const auto Reject = [&](Wire::AdmissionRejectReason Reason) {
		return LanReply{Peer, Wire::AdmissionReject{Hello->MessageSequence, Reason}};
	};
	if (Hello->Content != RequiredContent)
	{
		return Reject(Wire::AdmissionRejectReason::IncompatibleContent);
	}
	if (Hello->Rules != LanAdmissionRulesFor(RequiredContent))
	{
		return Reject(Wire::AdmissionRejectReason::IncompatibleRules);
	}
	LanJoinKey Key{};
	if (Hello->Credentials.size() != Key.size() || std::ranges::equal(Hello->Credentials, Key))
	{
		return Reject(Wire::AdmissionRejectReason::CredentialsRejected);
	}
	std::ranges::copy(Hello->Credentials, Key.begin());

	Resident* MatchingKey = nullptr;
	std::optional<Resident>* Free = nullptr;
	for (auto& Slot : Residents)
	{
		if (!Slot)
		{
			if (!Free)
			{
				Free = &Slot;
			}
			continue;
		}
		if (Slot->Peer == Peer && Slot->Key != Key)
		{
			return Reject(Wire::AdmissionRejectReason::InvalidState);
		}
		if (Slot->Key == Key)
		{
			MatchingKey = &*Slot;
		}
	}
	if (MatchingKey)
	{
		const auto Recovery = MatchingKey->Transfer.State().RecoveryState();
		if (MatchingKey->Quarantined || !Recovery || (!InitialMapAvailable && Recovery->Owner.Worker == InitialMap))
		{
			return Reject(Wire::AdmissionRejectReason::ServerBusy);
		}
		if (MatchingKey->Peer.Handle && MatchingKey->Peer != Peer)
		{
			return Reject(Wire::AdmissionRejectReason::CredentialsRejected);
		}
		if (!MatchingKey->Peer.Handle)
		{
			// A reconnect may bind the existing body again after one or more map epochs.
			MatchingKey->MapEpoch = std::max(static_cast<u32>(Peer.Generation), NextMapEpoch(MatchingKey->MapEpoch));
			MatchingKey->Peer = Peer;
		}
		MatchingKey->Sequence = Hello->MessageSequence;
		return Grant(*MatchingKey);
	}
	if (!InitialMapAvailable)
	{
		return Reject(Wire::AdmissionRejectReason::ServerBusy);
	}
	if (!Free || LastProfile == std::numeric_limits<u64>::max())
	{
		return Reject(Wire::AdmissionRejectReason::ServerFull);
	}
	try
	{
		const TransferSubject Survivor{World, LastProfile + 1, 1};
		const auto Journal = JournalDirectory.empty() ? std::filesystem::path{} :
			JournalDirectory / (std::to_string(Survivor.Profile) + "-" + std::to_string(Survivor.Life) + ".ctj");
		Free->emplace(Key, Peer, Hello->MessageSequence, Survivor, MapLease{InitialMap, 1}, InitialSnapshot, Journal);
		++LastProfile;
	}
	catch (...)
	{
		return Reject(Wire::AdmissionRejectReason::ServerBusy);
	}
	return {};
}

void LanAdmissions::Disconnect(TransportPeer Peer) noexcept
{
	if (!Peer.Handle)
	{
		return;
	}
	for (auto& Slot : Residents)
	{
		if (Slot && Slot->Peer == Peer)
		{
			const auto Recovery = Slot->Transfer.State().RecoveryState();
			if (!Slot->InFlight && Recovery && Recovery->Owner.Generation == 1 &&
				Slot->Transfer.State().Phase() == TransferPhase::Activating)
			{
				Slot.reset(); // Nothing reached the worker, so there is no body to retain.
			}
			else
			{
				Slot->Peer = {};
			}
			return;
		}
	}
}

std::size_t LanAdmissions::DisableWorker(MapWorker Worker, xr_span<TransportPeer, MaxLanSurvivors> Peers) noexcept
{
	if (Worker == InitialMap)
	{
		InitialMapAvailable = false;
	}
	std::size_t Count = 0;
	for (auto& Entry : Residents)
	{
		const auto Recovery = Entry ? Entry->Transfer.State().RecoveryState() : std::nullopt;
		if (Recovery && Recovery->Owner.Worker == Worker && Entry->Peer.Handle && !Entry->AwaitingReassignment)
		{
			const auto Peer = Entry->Peer;
			Peers[Count++] = Peer;
			Disconnect(Peer);
		}
	}
	return Count;
}

std::size_t LanAdmissions::UnassignablePeers(xr_span<TransportPeer, MaxLanSurvivors> Peers,
	std::optional<MapWorker> Unavailable) const noexcept
{
	std::size_t Count = 0;
	for (const auto& Entry : Residents)
	{
		if (!Entry || !Entry->Peer.Handle)
		{
			continue;
		}
		const auto& State = Entry->Transfer.State();
		const auto Recovery = State.RecoveryState();
		if (Entry->Quarantined || (Unavailable && State.Phase() == TransferPhase::WaitingForWorker &&
			Recovery && Recovery->Owner.Worker == *Unavailable))
		{
			Peers[Count++] = Entry->Peer;
		}
	}
	return Count;
}

void LanAdmissions::WorkerStopped(MapWorker Worker) noexcept
{
	for (auto& Entry : Residents)
	{
		if (!Entry || Entry->Quarantined)
		{
			continue;
		}
		if (Entry->InFlight && Entry->InFlight->Lease.Worker == Worker)
		{
			Entry->InFlight.reset();
		}
		(void)Entry->Transfer.State().WorkerStopped(Worker);
	}
}

bool LanAdmissions::NeedsReplacement(MapWorker Worker) const noexcept
{
	return std::ranges::any_of(Residents, [&](const auto& Entry) {
		if (!Entry || Entry->Quarantined || Entry->Transfer.State().Phase() != TransferPhase::WaitingForWorker)
		{
			return false;
		}
		const auto Recovery = Entry->Transfer.State().RecoveryState();
		return Recovery && Recovery->Owner.Worker == Worker;
	});
}

void LanAdmissions::WorkerReplaced(MapWorker Worker) noexcept
{
	if (Worker.Map == InitialMap.Map && Worker.Incarnation > InitialMap.Incarnation)
	{
		InitialMap = Worker;
		InitialMapAvailable = true;
	}
	for (auto& Entry : Residents)
	{
		if (Entry && !Entry->Quarantined)
		{
			(void)Entry->Transfer.State().RestoreOn(Worker);
		}
	}
}

std::optional<EntityRef> LanAdmissions::BodyFor(TransportPeer Peer) const noexcept
{
	for (const auto& Entry : Residents)
	{
		if (Entry && Peer.Handle && Entry->Peer == Peer && Grant(*Entry))
		{
			return Entry->Body;
		}
	}
	return {};
}

std::optional<MapWorker> LanAdmissions::WorkerFor(TransportPeer Peer) const noexcept
{
	for (const auto& Entry : Residents)
	{
		if (Entry && Peer.Handle && Entry->Peer == Peer && Entry->Body && !Entry->Quarantined)
		{
			const auto& State = Entry->Transfer.State();
			const auto Recovery = State.RecoveryState();
			// Stop source ingress before dispatching the fence. A declined fence keeps the same scope.
			if (State.Phase() != TransferPhase::Fencing && Recovery && State.CanPublish(Recovery->Subject, Recovery->Owner))
			{
				return Recovery->Owner.Worker;
			}
			return {};
		}
	}
	return {};
}

std::optional<LanReply> LanAdmissions::Grant(const Resident& Entry) const noexcept
{
	const auto& State = Entry.Transfer.State();
	const auto Lease = State.RecoveryState();
	if (!Entry.Peer.Handle || Entry.Quarantined || !Lease || !State.CanPublish(Lease->Subject, Lease->Owner))
	{
		return {};
	}
	return LanReply{Entry.Peer, LanGrant{Lease->Subject, Lease->Owner, Entry.MapEpoch, Entry.Sequence}};
}

std::optional<TransportPeer> LanAdmissions::PeerFor(TransferSubject Survivor, MapLease Source) const noexcept
{
	for (const auto& Entry : Residents)
	{
		if (Entry && !Entry->Quarantined && Entry->Peer.Handle && Entry->Transfer.State().CanPublish(Survivor, Source))
		{
			return Entry->Peer;
		}
	}
	return {};
}

bool LanAdmissions::BeginTransfer(TransferSubject Survivor, MapLease Source, EntityRef Body,
	MapWorker Destination, u32 Arrival) noexcept
{
	for (auto& Entry : Residents)
	{
		if (Entry && !Entry->Quarantined && Entry->Peer.Handle && Entry->Body == Body && Entry->Transfer.State().CanPublish(Survivor, Source))
		{
			auto& State = Entry->Transfer.State();
			const auto Recovery = State.RecoveryState();
			return !JournalDirectory.empty() && Recovery && Recovery->Transfer != u64(-1) &&
				State.Begin(Recovery->Transfer + 1, Destination, Arrival);
		}
	}
	return false;
}

std::optional<MapWorker> LanAdmissions::PendingDestination(TransferSubject Survivor, MapLease Source) const noexcept
{
	for (const auto& Entry : Residents)
	{
		if (!Entry || Entry->Quarantined || Entry->Transfer.State().Phase() != TransferPhase::AwaitingCommit)
		{
			continue;
		}
		const auto& State = Entry->Transfer.State();
		const auto Recovery = State.RecoveryState();
		if (Recovery && Recovery->Subject == Survivor && Recovery->Owner == Source)
		{
			return State.DestinationWorker();
		}
	}
	return {};
}

bool LanAdmissions::IsCommittedActivation(const WorkerCommand& Command) const noexcept
{
	if (Command.Operation != WorkerOperation::Activate)
	{
		return false;
	}
	return std::ranges::any_of(Residents, [&](const auto& Entry) {
		if (!Entry || Entry->Quarantined || Entry->InFlight != Command || Entry->Transfer.State().NextCommand() != Command)
		{
			return false;
		}
		const auto& Commit = Entry->Transfer.LastCommit();
		return Commit && Commit->Subject == Command.Subject && Commit->Transfer == Command.Transfer &&
			Commit->Destination == Command.Lease && Commit->Arrival == Command.Arrival && Commit->Snapshot == Command.Snapshot;
	});
}

void LanAdmissions::CommitReadyTransfers(xr_span<const MapWorker> Available) noexcept
{
	for (auto& Entry : Residents)
	{
		if (!Entry || Entry->Quarantined || Entry->Transfer.State().Phase() != TransferPhase::AwaitingCommit)
		{
			continue;
		}
		const auto Destination = Entry->Transfer.State().DestinationWorker();
		if (Destination && std::ranges::find(Available, *Destination) != Available.end())
		{
			if (!Entry->Transfer.Commit() && Entry->Transfer.State().Phase() == TransferPhase::RecoveryRequired)
			{
				Entry->Quarantined = true;
				std::fprintf(stderr, "COOP-003 coordinator phase=transfer-journal-indeterminate\n");
			}
		}
	}
}

std::optional<LanWorkerCommand> LanAdmissions::BeginWorkerCommand(MapWorker Worker) noexcept
{
	if ((Worker == InitialMap && !InitialMapAvailable) || std::ranges::any_of(Residents, [&](const auto& Entry) {
		return Entry && Entry->InFlight && Entry->InFlight->Lease.Worker == Worker;
	}))
	{
		return {};
	}
	std::optional<WorkerCommand> Next;
	Resident* Selected = nullptr;
	for (auto& Entry : Residents)
	{
		if (!Entry || Entry->InFlight || Entry->Quarantined)
		{
			continue;
		}
		const auto Candidate = Entry->Transfer.State().NextCommand();
		if (Candidate && Candidate->Lease.Worker == Worker && (!Next || Candidate->Subject.Profile < Next->Subject.Profile))
		{
			Next = Candidate;
			Selected = &*Entry;
		}
	}
	if (!Selected)
	{
		return {};
	}
	xr_span<const u8> Snapshot;
	if (Next->Operation == WorkerOperation::Activate)
	{
		if (!Selected->Transfer.SaveLease())
		{
			Selected->Quarantined = true;
			std::fprintf(stderr, "COOP-003 coordinator phase=transfer-lease-write-failed profile=%llu\n",
				static_cast<unsigned long long>(Next->Subject.Profile));
			return {};
		}
		Snapshot = Selected->Transfer.Snapshot();
	}
	Selected->InFlight = Next;
	return LanWorkerCommand{*Next, Snapshot};
}

std::expected<std::optional<LanReply>, LanTransferError> LanAdmissions::CompleteWorkerCommand(
	MapWorker Worker, const Ipc::WorkerExchange& Result)
{
	const auto& Reply = Result.Reply;
	for (auto& Entry : Residents)
	{
		if (!Entry || Entry->InFlight != Reply.Command || Reply.Command.Lease.Worker != Worker)
		{
			continue;
		}
		if (Entry->Transfer.State().NextCommand() != Reply.Command)
		{
			Entry->InFlight.reset(); // The other worker stopped while this validated reply was in transit.
			return std::nullopt;
		}
		if (Reply.Body && (!Reply.Body->IsAssigned() || Reply.Body->LifeId != Reply.Command.Subject.Life))
		{
			return std::unexpected(LanTransferError::UnexpectedWorkerReply);
		}
		if (!Entry->Transfer.Accept(Worker, Result))
		{
			if (Entry->Transfer.HasJournalError())
			{
				Entry->InFlight.reset();
				Entry->Quarantined = true;
				std::fprintf(stderr, "COOP-003 coordinator phase=transfer-fence-write-failed profile=%llu\n",
					static_cast<unsigned long long>(Reply.Command.Subject.Profile));
				return std::nullopt;
			}
			return std::unexpected(LanTransferError::UnexpectedWorkerReply);
		}
		Entry->InFlight.reset();
		if (Reply.Command.Operation == WorkerOperation::Activate)
		{
			Entry->Body = Reply.Body;
			Entry->AwaitingReassignment = false;
			return Grant(*Entry);
		}
		if (Reply.Command.Operation == WorkerOperation::Fence && Reply.Accepted)
		{
			Entry->Body.reset();
			Entry->MapEpoch = NextMapEpoch(Entry->MapEpoch);
			Entry->AwaitingReassignment = true;
		}
		return std::nullopt;
	}
	return std::unexpected(LanTransferError::UnexpectedWorkerReply);
}
}
