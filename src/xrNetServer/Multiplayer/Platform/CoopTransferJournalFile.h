#pragma once

#include "../CoopTransferJournal.h"

namespace Multiplayer::Coop::Detail
{
[[nodiscard]] TransferWriteResult ReplaceTransferJournalFile(const std::filesystem::path& File,
	xr_span<const u8> Bytes);
}
