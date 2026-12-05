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
inline constexpr Wire::CompatibilityId LanAdmissionRules{'C', 'O', 'O', 'P', 1};
using LanJoinKey = xr_array<u8, 16>;

struct LanGrant
{
	TransferSubject Survivor;
	MapLease Lease;
	u32 ConnectionEpoch;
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

enum class LanActivationError { UnexpectedWorkerReply };

// One serialized coordinator owns the reservations and the first map's activation lane.
class LanAdmissions
{
public:
	LanAdmissions(WorldIdentity World, MapWorker InitialMap, Ipc::SnapshotPayload InitialSnapshot);
	LanAdmissions(const LanAdmissions&) = delete;
	LanAdmissions& operator=(const LanAdmissions&) = delete;

	[[nodiscard]] std::optional<LanReply> Receive(TransportPeer Peer, xr_span<const u8> Packet) noexcept;
	void Disconnect(TransportPeer Peer) noexcept;
	[[nodiscard]] std::size_t DisableInitialMap(xr_span<TransportPeer, MaxLanSurvivors> Peers) noexcept;
	[[nodiscard]] std::optional<EntityRef> BodyFor(TransportPeer Peer) const noexcept;
	[[nodiscard]] std::optional<WorkerCommand> BeginActivation() noexcept;
	[[nodiscard]] bool AwaitingWorker() const noexcept { return InFlight != nullptr; }
	[[nodiscard]] xr_span<const u8> ActivationSnapshot() const noexcept;
	[[nodiscard]] std::expected<std::optional<LanReply>, LanActivationError> CompleteActivation(
		MapWorker Worker, const Ipc::WorkerExchange& Result);

private:
	struct Resident
	{
		Resident(LanJoinKey Key, TransportPeer Peer, u32 Sequence, TransferSubject Survivor,
			MapLease Lease, const Ipc::SnapshotPayload& InitialSnapshot);

		LanJoinKey Key;
		TransportPeer Peer;
		u32 Sequence;
		CoordinatorTransfer Transfer;
		std::optional<EntityRef> Body;
	};

	[[nodiscard]] std::optional<LanReply> Grant(const Resident& Entry) const noexcept;

	WorldIdentity World;
	MapWorker InitialMap;
	Ipc::SnapshotPayload InitialSnapshot;
	u64 LastProfile = 0;
	xr_array<std::optional<Resident>, MaxLanSurvivors> Residents{};
	Resident* InFlight = nullptr;
	bool InitialMapAvailable = true;
};
}
