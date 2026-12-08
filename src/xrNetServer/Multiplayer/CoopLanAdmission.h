#pragma once

#include "AdmissionReject.h"
#include "ClientHello.h"
#include "CoopCoordinatorTransfer.h"
#include "JoinTypes.h"
#include "TransportInbox.h"

#include <variant>

namespace Multiplayer::Coop
{
inline constexpr std::size_t MaxLanSurvivors = 16;
inline constexpr u32 CoopNpcParticipantBase = 0x80000000u;

[[nodiscard]] constexpr bool IsCoopSurvivorProfile(u64 Profile) noexcept
{
	return Profile != 0 && Profile < CoopNpcParticipantBase;
}

[[nodiscard]] constexpr ParticipantId CoopNpcParticipant(u16 ObjectId) noexcept
{
	return {CoopNpcParticipantBase | ObjectId};
}
inline constexpr Wire::CompatibilityId LanAdmissionRules{'C', 'O', 'O', 'P', 1};
using LanJoinKey = xr_array<u8, 16>;

// A pinned guest must use a rules tag older coordinators will reject.
[[nodiscard]] inline constexpr Wire::CompatibilityId LanAdmissionRulesFor(const Wire::CompatibilityId& Content) noexcept
{
	return Content == Wire::CompatibilityId{} ? LanAdmissionRules : Wire::CompatibilityId{'C', 'O', 'O', 'P', 2};
}

struct LanGrant
{
	TransferSubject Survivor;
	MapLease Lease;
	u32 ConnectionEpoch; // Logical epoch of this survivor's map assignment.
	u32 MessageSequence;

	bool operator==(const LanGrant&) const = default;
};

[[nodiscard]] std::optional<std::size_t> EncodeLanGrant(const LanGrant& Grant, xr_span<u8> Output) noexcept;
[[nodiscard]] std::optional<LanGrant> DecodeLanGrant(xr_span<const u8> Bytes) noexcept;

namespace Detail
{
inline constexpr std::size_t GrantPayloadSize = 32;
[[nodiscard]] bool ValidGrant(const LanGrant&) noexcept;
void WriteGrant(const LanGrant&, xr_span<u8, GrantPayloadSize>) noexcept;
[[nodiscard]] LanGrant ReadGrant(JoinIdentity, u32 Sequence, xr_span<const u8, GrantPayloadSize>) noexcept;
}

struct LanReply
{
	TransportPeer Peer;
	std::variant<LanGrant, Wire::AdmissionReject> Message;
};

enum class LanTransferError { UnexpectedWorkerReply };

struct LanWorkerCommand
{
	WorkerCommand Command;
	xr_span<const u8> Snapshot; // Borrowed until the next transfer update for this life.
};

// Owns each admitted life, its live body, transfer and retained journal on the coordinator lane.
class LanAdmissions
{
public:
	LanAdmissions(WorldIdentity World, MapWorker InitialMap, Ipc::SnapshotPayload InitialSnapshot,
		std::filesystem::path JournalDirectory = {}, Wire::CompatibilityId RequiredContent = {});
	LanAdmissions(const LanAdmissions&) = delete;
	LanAdmissions& operator=(const LanAdmissions&) = delete;

	[[nodiscard]] std::optional<LanReply> Receive(TransportPeer Peer, xr_span<const u8> Packet) noexcept;
	void Disconnect(TransportPeer Peer) noexcept;
	[[nodiscard]] std::size_t DisableWorker(MapWorker Worker, xr_span<TransportPeer, MaxLanSurvivors> Peers) noexcept;
	[[nodiscard]] std::size_t UnassignablePeers(xr_span<TransportPeer, MaxLanSurvivors> Peers,
		std::optional<MapWorker> Unavailable = {}) const noexcept;
	void WorkerStopped(MapWorker Worker) noexcept;
	[[nodiscard]] bool NeedsReplacement(MapWorker Worker) const noexcept;
	void WorkerReplaced(MapWorker Worker) noexcept;
	[[nodiscard]] std::optional<EntityRef> BodyFor(TransportPeer Peer) const noexcept;
	[[nodiscard]] std::optional<MapWorker> WorkerFor(TransportPeer Peer) const noexcept;
	[[nodiscard]] std::optional<TransportPeer> PeerFor(TransferSubject, MapLease Source) const noexcept;
	// The caller resolves the destination from the live worker roster and an authored route.
	[[nodiscard]] bool BeginTransfer(TransferSubject, MapLease Source, EntityRef Body,
		MapWorker Destination, u32 Arrival) noexcept;
	[[nodiscard]] std::optional<MapWorker> PendingDestination(TransferSubject, MapLease Source) const noexcept;
	[[nodiscard]] bool IsCommittedActivation(const WorkerCommand&) const noexcept;
	void CommitReadyTransfers(xr_span<const MapWorker> Available) noexcept;
	[[nodiscard]] std::optional<LanWorkerCommand> BeginWorkerCommand(MapWorker Worker) noexcept;
	[[nodiscard]] std::expected<std::optional<LanReply>, LanTransferError> CompleteWorkerCommand(
		MapWorker Worker, const Ipc::WorkerExchange& Result);

private:
	struct Resident
	{
		Resident(LanJoinKey Key, TransportPeer Peer, u32 Sequence, TransferSubject Survivor,
			MapLease Lease, const Ipc::SnapshotPayload& InitialSnapshot, std::filesystem::path Journal);

		LanJoinKey Key;
		TransportPeer Peer;
		u32 Sequence;
		u32 MapEpoch;
		CoordinatorTransfer Transfer;
		std::optional<EntityRef> Body;
		std::optional<WorkerCommand> InFlight;
		bool AwaitingReassignment = false;
		bool Quarantined = false;
	};

	[[nodiscard]] std::optional<LanReply> Grant(const Resident& Entry) const noexcept;

	WorldIdentity World;
	Wire::CompatibilityId RequiredContent;
	MapWorker InitialMap;
	Ipc::SnapshotPayload InitialSnapshot;
	std::filesystem::path JournalDirectory;
	u64 LastProfile = 0;
	xr_array<std::optional<Resident>, MaxLanSurvivors> Residents{};
	bool InitialMapAvailable = true;
};
}
