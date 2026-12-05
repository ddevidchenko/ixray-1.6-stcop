#pragma once

#include "CoopWorkerIpc.h"

#include <filesystem>

namespace Multiplayer::Coop
{
struct TransferJournalRecord
{
	TransferRecovery Recovery;
	std::optional<TransferCommit> Commit;
	Ipc::SnapshotPayload Payload;
	bool operator==(const TransferJournalRecord&) const = default;
};

// On the owning coordinator lane, replace the previous record and payload together.
[[nodiscard]] TransferWriteResult WriteTransferJournal(const std::filesystem::path& File, const TransferRecovery& Recovery,
	const std::optional<TransferCommit>& Commit, xr_span<const u8> Snapshot) noexcept;
[[nodiscard]] std::optional<TransferJournalRecord> ReadTransferJournal(const std::filesystem::path& File,
	TransferSubject Subject) noexcept;
}
