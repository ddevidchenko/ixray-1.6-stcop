#include "CoopLanAdmission.h"

namespace Multiplayer::Coop
{
std::optional<std::size_t> EncodeLanGrant(const LanGrant&, xr_span<u8>) noexcept
{
	return {};
}

std::optional<LanGrant> DecodeLanGrant(xr_span<const u8>) noexcept
{
	return {};
}

LanAdmissions::LanAdmissions(WorldIdentity World, MapWorker InitialMap, Ipc::SnapshotPayload InitialSnapshot)
	: World(World), InitialMap(InitialMap), InitialSnapshot(std::move(InitialSnapshot))
{
}

std::optional<LanReply> LanAdmissions::Receive(TransportPeer, xr_span<const u8>)
{
	return {};
}

void LanAdmissions::Disconnect(TransportPeer) noexcept
{
}

std::optional<WorkerCommand> LanAdmissions::BeginActivation() noexcept
{
	return {};
}

xr_span<const u8> LanAdmissions::ActivationSnapshot() const noexcept
{
	return {};
}

std::expected<std::optional<LanReply>, LanActivationError> LanAdmissions::CompleteActivation(
	MapWorker, const Ipc::WorkerExchange&)
{
	return std::unexpected(LanActivationError::UnexpectedWorkerReply);
}
}
