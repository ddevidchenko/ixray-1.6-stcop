#include "CoopLanAdmission.h"
#include "BoundMessage.h"
#include "WireEndian.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Multiplayer::Coop
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr u64 InitialSnapshotReference = 1;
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

LanAdmissions::LanAdmissions(WorldIdentity World, MapWorker InitialMap, Ipc::SnapshotPayload InitialSnapshot)
	: World(World), InitialMap(InitialMap), InitialSnapshot(std::move(InitialSnapshot))
{
}

LanAdmissions::Resident::Resident(LanJoinKey Key, TransportPeer Peer, u32 Sequence, TransferSubject Survivor,
	MapLease Lease, const Ipc::SnapshotPayload& InitialSnapshot)
	: Key(Key), Peer(Peer), Sequence(Sequence), Transfer(Survivor, Lease, InitialSnapshotReference, InitialSnapshot)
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
	if (!InitialMapAvailable)
	{
		return Reject(Wire::AdmissionRejectReason::ServerBusy);
	}
	if (Hello->Rules != LanAdmissionRules)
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
		if (MatchingKey->Peer.Handle && MatchingKey->Peer != Peer)
		{
			return Reject(Wire::AdmissionRejectReason::CredentialsRejected);
		}
		MatchingKey->Peer = Peer;
		MatchingKey->Sequence = Hello->MessageSequence;
		return Grant(*MatchingKey);
	}
	if (!Free || LastProfile == std::numeric_limits<u64>::max())
	{
		return Reject(Wire::AdmissionRejectReason::ServerFull);
	}
	try
	{
		Free->emplace(Key, Peer, Hello->MessageSequence, TransferSubject{World, LastProfile + 1, 1},
			MapLease{InitialMap, 1}, InitialSnapshot);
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
			if (&*Slot != InFlight && Slot->Transfer.State().Phase() == TransferPhase::Activating)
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

std::size_t LanAdmissions::DisableInitialMap(xr_span<TransportPeer, MaxLanSurvivors> Peers) noexcept
{
	InitialMapAvailable = false;
	InFlight = nullptr;
	std::size_t Count = 0;
	for (auto& Entry : Residents)
	{
		if (Entry && Entry->Peer.Handle)
		{
			Peers[Count++] = std::exchange(Entry->Peer, {});
		}
	}
	return Count;
}

std::optional<EntityRef> LanAdmissions::BodyFor(TransportPeer Peer) const noexcept
{
	if (Peer.Handle)
	{
		for (const auto& Entry : Residents)
		{
			if (Entry && Entry->Peer == Peer)
			{
				return Entry->Body;
			}
		}
	}
	return {};
}

std::optional<LanReply> LanAdmissions::Grant(const Resident& Entry) const noexcept
{
	const auto& State = Entry.Transfer.State();
	const auto Lease = State.RecoveryState();
	if (!Entry.Peer.Handle || !Lease || !State.CanPublish(Lease->Subject, Lease->Owner))
	{
		return {};
	}
	return LanReply{Entry.Peer, LanGrant{Lease->Subject, Lease->Owner, static_cast<u32>(Entry.Peer.Generation), Entry.Sequence}};
}

std::optional<WorkerCommand> LanAdmissions::BeginActivation() noexcept
{
	if (!InitialMapAvailable || InFlight)
	{
		return {};
	}
	std::optional<WorkerCommand> Next;
	for (auto& Slot : Residents)
	{
		if (!Slot)
		{
			continue;
		}
		const auto Candidate = Slot->Transfer.State().NextCommand();
		if (Candidate && Candidate->Operation == WorkerOperation::Activate &&
			(!Next || Candidate->Subject.Profile < Next->Subject.Profile))
		{
			Next = Candidate;
			InFlight = &*Slot;
		}
	}
	return Next;
}

xr_span<const u8> LanAdmissions::ActivationSnapshot() const noexcept
{
	return InFlight ? InFlight->Transfer.Snapshot() : xr_span<const u8>{};
}

std::expected<std::optional<LanReply>, LanActivationError> LanAdmissions::CompleteActivation(
	MapWorker Worker, const Ipc::WorkerExchange& Result)
{
	const auto& Body = Result.Reply.Body;
	if (!InFlight || Result.Reply.Command.Operation != WorkerOperation::Activate ||
		(Body && (!Body->IsAssigned() || Body->LifeId != Result.Reply.Command.Subject.Life)) ||
		!InFlight->Transfer.Accept(Worker, Result))
	{
		return std::unexpected(LanActivationError::UnexpectedWorkerReply);
	}
	InFlight->Body = Body;
	return Grant(*std::exchange(InFlight, nullptr));
}
}
