#include "CoopCoordinatorTransfer.h"

#include <utility>

namespace Multiplayer::Coop
{
CoordinatorTransfer::CoordinatorTransfer(TransferSubject Subject, MapLease Lease, u64 Reference, Ipc::SnapshotPayload Payload,
	std::filesystem::path Journal)
	: Transfer(Subject, Lease, Reference), Retained(std::move(Payload)), Journal(std::move(Journal))
{
}

CoordinatorTransfer::CoordinatorTransfer(TransferJournalRecord Saved, std::filesystem::path Journal)
	: Transfer(Saved.Recovery), Retained(std::move(Saved.Payload)), Journal(std::move(Journal)), Committed(Saved.Commit)
{
}

bool CoordinatorTransfer::SaveLease() const noexcept { return false; }
bool CoordinatorTransfer::Accept(MapWorker, const Ipc::WorkerExchange&) { return false; }
bool CoordinatorTransfer::Commit() noexcept { return false; }
}
