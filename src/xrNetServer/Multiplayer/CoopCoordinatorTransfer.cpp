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

bool CoordinatorTransfer::SaveLease() const noexcept
{
	auto Recovery = Transfer.RecoveryState();
	if (Recovery && Committed)
	{
		// A later prepare can advance the in-memory transfer ID without changing the saved snapshot.
		Recovery->Transfer = Committed->Transfer;
	}
	return Recovery && (Journal.empty() ||
		WriteTransferJournal(Journal, *Recovery, Committed, Retained) == TransferWriteResult::Stored);
}

bool CoordinatorTransfer::Accept(MapWorker Worker, const Ipc::WorkerExchange& Exchange)
{
	const auto& Reply = Exchange.Reply;
	if (Reply.Command.Lease.Worker != Worker || Transfer.NextCommand() != Reply.Command)
	{
		return false;
	}
	if (Reply.Command.Operation != WorkerOperation::Fence || !Reply.Accepted)
	{
		return Exchange.Payload.empty() && Transfer.AcceptReply(Reply);
	}

	const auto Previous = Transfer.RecoveryState();
	const auto Frozen = Transfer.FenceRecovery(Reply);
	if (!Previous || !Frozen || Retained.empty() != Exchange.Payload.empty() ||
		(!Retained.empty() && Frozen->Snapshot <= Previous->Snapshot) || Exchange.Payload.size() > Ipc::MaxSnapshotPayload)
	{
		return false;
	}

	auto Captured = Exchange.Payload;
	if (!Journal.empty() && WriteTransferJournal(Journal, *Frozen, {}, Captured) != TransferWriteResult::Stored)
	{
		JournalFailed = true;
		return false;
	}
	if (!Transfer.AcceptReply(Reply))
	{
		return false;
	}
	Retained = std::move(Captured);
	Committed.reset();
	return true;
}

bool CoordinatorTransfer::Commit() noexcept
{
	return Transfer.Commit(StoreCommit, this);
}

TransferWriteResult CoordinatorTransfer::StoreCommit(void* Context, const TransferCommit& Value) noexcept
{
	auto& Self = *static_cast<CoordinatorTransfer*>(Context);
	const TransferRecovery Recovery{Value.Subject, Value.Transfer, Value.Destination, Value.Destination.Generation,
		Value.Arrival, Value.Snapshot};
	const auto Result = Self.Journal.empty() ? TransferWriteResult::Stored :
		WriteTransferJournal(Self.Journal, Recovery, Value, Self.Retained);
	if (Result == TransferWriteResult::Stored)
	{
		Self.Committed = Value;
	}
	return Result;
}
}
