#include "CoopTransferJournal.h"
#include "CoopCoordinatorTransfer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <limits>

namespace CoopTransferJournalTests
{
namespace
{
using namespace Multiplayer::Coop;
namespace fs = std::filesystem;

constexpr TransferSubject Survivor{{41, 5}, 18, 2};
constexpr MapLease Source{{0, 3}, 15};
constexpr MapLease Destination{{2, 4}, 16};
constexpr TransferRecovery Fenced{Survivor, 31, Source, Destination.Generation, 0, 71};
constexpr TransferCommit Committed{Survivor, 31, Source, Destination, 12, 71};
constexpr TransferRecovery Arriving{Survivor, 31, Destination, Destination.Generation, 12, 71};
const Ipc::SnapshotPayload Payload{0, 8, 255, 0, 1, 200};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

bool CheckFiles(const fs::path& Directory)
{
	const auto File = Directory / "survivor.ctj";
	bool Passed = Expect("missing journals cannot implicitly start a new survivor", !ReadTransferJournal(File, Survivor));
	Passed &= Expect("fenced source ownership and exact bytes survive reopening the journal",
		WriteTransferJournal(File, Fenced, {}, Payload) == TransferWriteResult::Stored &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Fenced, {}, Payload});
	const auto Orphan = Directory / "survivor.ctj.pending";
	Passed &= Expect("an unpublished journal file cannot replace the last valid record on recovery",
		WriteTransferJournal(Orphan, Arriving, Committed, Payload) == TransferWriteResult::Stored &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Fenced, {}, Payload});

	auto Invalid = Committed;
	++Invalid.Snapshot;
	Passed &= Expect("a commit with a different snapshot reference is rejected without replacing the source checkpoint",
		WriteTransferJournal(File, Arriving, Invalid, Payload) == TransferWriteResult::Unchanged &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Fenced, {}, Payload});
	const Ipc::SnapshotPayload Oversized(Ipc::MaxSnapshotPayload + 1);
	Passed &= Expect("an oversized snapshot cannot replace the source checkpoint",
		WriteTransferJournal(File, Arriving, Committed, Oversized) == TransferWriteResult::Unchanged &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Fenced, {}, Payload});
	const auto Blocked = Directory / "missing parent" / "survivor.ctj";
	Passed &= Expect("a staging failure leaves the existing checkpoint readable",
		WriteTransferJournal(Blocked, Arriving, Committed, Payload) == TransferWriteResult::Unchanged &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Fenced, {}, Payload});

	if (!Expect("commit and survivor bytes replace source ownership in one record",
		WriteTransferJournal(File, Arriving, Committed, Payload) == TransferWriteResult::Stored &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Arriving, Committed, Payload}))
	{
		return false;
	}
	auto Foreign = Survivor;
	++Foreign.World.WorldEpoch;
	Passed &= Expect("a journal from a different world epoch or profile cannot restore this survivor",
		!ReadTransferJournal(File, Foreign));
	Foreign = Survivor;
	++Foreign.Profile;
	Passed &= Expect("the record binds the persistent survivor identity", !ReadTransferJournal(File, Foreign));
	Foreign = Survivor;
	++Foreign.Life;
	Passed &= Expect("the record binds the survivor life", !ReadTransferJournal(File, Foreign));

	const auto CheckDamage = [&](const char* Description, auto Damage) {
		if (WriteTransferJournal(Orphan, Arriving, Committed, Payload) != TransferWriteResult::Stored)
		{
			return false;
		}
		Damage(Orphan);
		return Expect(Description, !ReadTransferJournal(Orphan, Survivor));
	};
	Passed &= CheckDamage("a truncated record never supplies a partial snapshot", [](const fs::path& Path) {
		fs::resize_file(Path, fs::file_size(Path) - 1);
	});
	Passed &= CheckDamage("extra bytes are rejected", [](const fs::path& Path) {
		std::ofstream(Path, std::ios::binary | std::ios::app).put('x');
	});
	Passed &= CheckDamage("a corrupted snapshot byte is detected", [](const fs::path& Path) {
		std::fstream Stream(Path, std::ios::binary | std::ios::in | std::ios::out);
		Stream.seekp(-5, std::ios::end);
		Stream.put('x');
	});
	return Passed;
}

bool CheckRecovery()
{
	bool Passed = true;
	for (const auto& Saved : {Fenced, Arriving})
	{
		MapTransfer Host(Saved);
		const MapWorker Replacement{Saved.Owner.Worker.Map, Saved.Owner.Worker.Incarnation + 1};
		Passed &= Expect("recovery waits for a new worker on the saved map and can never publish the dead lease",
			Host.Phase() == TransferPhase::WaitingForWorker && !Host.NextCommand() &&
			!Host.CanPublish(Survivor, Saved.Owner) && !Host.RestoreOn(Saved.Owner.Worker) &&
			!Host.RestoreOn({Saved.Owner.Worker.Map + 1, Replacement.Incarnation}));
		const bool Restored = Host.RestoreOn(Replacement);
		const auto Grant = Host.NextCommand();
		Passed &= Expect("recovery grants a new generation with the saved transfer, arrival and snapshot",
			Restored && Grant && *Grant == WorkerCommand{Survivor, Saved.Transfer, WorkerOperation::Activate,
				{Replacement, Saved.LastGeneration + 1}, Saved.Arrival, Saved.Snapshot});
		if (Grant)
		{
			Passed &= Expect("the recovered grant is checkpointable before sending it",
				Host.RecoveryState() == TransferRecovery{Survivor, Saved.Transfer, Grant->Lease,
					Grant->Lease.Generation, Saved.Arrival, Saved.Snapshot});
			Passed &= Expect("a restored process rejects a pre-restart transfer ID",
				Host.AcceptReply({*Grant, true, 0}) && !Host.Begin(Saved.Transfer, {9, 1}, 1));
		}
	}
	auto Exhausted = Fenced;
	Exhausted.LastGeneration = std::numeric_limits<u64>::max();
	MapTransfer NoGeneration(Exhausted);
	Passed &= Expect("generation exhaustion fails closed across restart", !NoGeneration.RestoreOn({0, 4}) && !NoGeneration.NextCommand());
	return Passed;
}
}

bool CheckCoordinator(const fs::path& Directory)
{
	const auto File = Directory / "coordinator.ctj";
	CoordinatorTransfer Active(Survivor, Source, 70, Payload, File);
	auto& Transfer = Active.State();
	const auto Activate = Transfer.NextCommand();
	if (!Expect("coordinator stores its initial lease and accepts a bound activation", Activate && Active.SaveLease() &&
		Active.Accept(Source.Worker, {{*Activate, true, 0}, {}}) &&
		Transfer.Begin(Fenced.Transfer, Destination.Worker, Arriving.Arrival)))
	{
		return false;
	}
	const auto Prepare = Transfer.NextCommand();
	if (!Prepare || !Active.Accept(Destination.Worker, {{*Prepare, true, 0}, {}}))
	{
		return false;
	}
	const auto Fence = Transfer.NextCommand();
	if (!Fence)
	{
		return false;
	}
	const Ipc::WorkerExchange Frozen{{*Fence, true, Fenced.Snapshot}, {9, 0, 7}};
	bool Passed = Expect("a fence needs bytes from the bound worker before it can change retained state",
		!Active.Accept(Destination.Worker, Frozen) && !Active.Accept(Source.Worker, {Frozen.Reply, {}}) &&
		std::ranges::equal(Active.Snapshot(), Payload) && Transfer.NextCommand() == Fence);
	Passed &= Expect("the coordinator persists the source before committing the destination",
		Active.Accept(Source.Worker, Frozen) &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Fenced, {}, Frozen.Payload} &&
		Active.Commit() && Active.LastCommit() == Committed &&
		ReadTransferJournal(File, Survivor) == TransferJournalRecord{Arriving, Committed, Frozen.Payload});
	const auto Arrive = Transfer.NextCommand();
	const MapWorker Replacement{Destination.Worker.Map, Destination.Worker.Incarnation + 1};
	if (!Arrive || !Active.Accept(Destination.Worker, {{*Arrive, true, 0}, {}}) ||
		!Transfer.Begin(Fenced.Transfer + 1, Source.Worker, 3) || !Transfer.WorkerStopped(Destination.Worker) ||
		!Transfer.RestoreOn(Replacement))
	{
		return false;
	}
	const auto Recovery = Transfer.RecoveryState();
	Passed &= Expect("a worker lost during the next prepare restores the last durable commit with a fresh lease",
		Recovery && Active.SaveLease() && ReadTransferJournal(File, Survivor) == TransferJournalRecord{
			{Survivor, Committed.Transfer, Recovery->Owner, Recovery->LastGeneration, Committed.Arrival, Committed.Snapshot},
			Committed, Frozen.Payload});
	return Passed;
}

bool Run()
{
	const auto Stamp = std::chrono::steady_clock::now().time_since_epoch().count();
	const auto Directory = fs::temp_directory_path() / ("ixray-transfer-journal-" + std::to_string(Stamp));
	if (!fs::create_directory(Directory))
	{
		return false;
	}
	const bool Files = CheckFiles(Directory);
	const bool Coordinator = CheckCoordinator(Directory);
	std::error_code CleanupError;
	fs::remove_all(Directory, CleanupError);
	if (!CheckRecovery() || !Files || !Coordinator)
	{
		return false;
	}
	std::puts("Co-op transfer journal checks passed");
	return true;
}
}
