#include "CoopTransferJournal.h"

namespace Multiplayer::Coop
{
TransferWriteResult WriteTransferJournal(const std::filesystem::path&, const TransferRecovery&,
	const std::optional<TransferCommit>&, xr_span<const u8>) noexcept
{
	return TransferWriteResult::Unchanged;
}

std::optional<TransferJournalRecord> ReadTransferJournal(const std::filesystem::path&, TransferSubject) noexcept
{
	return {};
}
}
