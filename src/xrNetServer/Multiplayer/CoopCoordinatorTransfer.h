#pragma once

#include "CoopTransferJournal.h"

namespace Multiplayer::Coop
{
// One coordinator-owned survivor life. Its map lease and retained snapshot advance together.
class CoordinatorTransfer
{
public:
	CoordinatorTransfer(TransferSubject Subject, MapLease Lease, u64 Reference, Ipc::SnapshotPayload Payload = {},
		std::filesystem::path Journal = {});
	CoordinatorTransfer(TransferJournalRecord Saved, std::filesystem::path Journal);

	[[nodiscard]] MapTransfer& State() noexcept { return Transfer; }
	[[nodiscard]] const MapTransfer& State() const noexcept { return Transfer; }
	[[nodiscard]] xr_span<const u8> Snapshot() const noexcept { return Retained; }
	[[nodiscard]] const std::optional<TransferCommit>& LastCommit() const noexcept { return Committed; }
	[[nodiscard]] bool SaveLease() const noexcept;
	[[nodiscard]] bool HasJournalError() const noexcept { return JournalFailed; }
	[[nodiscard]] bool Accept(MapWorker Worker, const Ipc::WorkerExchange& Exchange);
	[[nodiscard]] bool Commit() noexcept;

private:
	static TransferWriteResult StoreCommit(void* Context, const TransferCommit& Value) noexcept;

	MapTransfer Transfer;
	Ipc::SnapshotPayload Retained;
	std::filesystem::path Journal;
	std::optional<TransferCommit> Committed;
	bool JournalFailed = false;
};
}
