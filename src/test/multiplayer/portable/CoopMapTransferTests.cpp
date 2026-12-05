#include "CoopMapTransfer.h"

#include <cstdio>
#include <limits>

namespace CoopMapTransferTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;

constexpr TransferSubject Survivor{{41, 12}, 110, 9};
constexpr TransferSubject Companion{{41, 12}, 111, 9};
constexpr MapWorker Cordon{0, 3};
constexpr MapWorker Swamps{1, 5};
constexpr MapWorker ReplacementCordon{0, 4};
constexpr MapWorker ReplacementSwamps{1, 6};
constexpr MapLease InitialLease{Cordon, 7};
constexpr u64 InitialSnapshot = 81;
constexpr u64 RetainedSnapshot = 82;
constexpr u32 Arrival = 17;
constexpr u64 Crossing = 11;

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

struct Journal
{
	std::optional<TransferCommit> Last;
	u32 Writes = 0;
	bool Writable = true;

	static TransferWriteResult Write(void* State, const TransferCommit& Commit) noexcept
	{
		auto& Self = *static_cast<Journal*>(State);
		++Self.Writes;
		if (Self.Writable)
		{
			Self.Last = Commit;
		}
		return Self.Writable ? TransferWriteResult::Stored : TransferWriteResult::Unchanged;
	}
};

struct Session
{
	MapTransfer Host{Survivor, InitialLease, InitialSnapshot};
	WorkerAuthority Source{Survivor, Cordon};
	WorkerAuthority Target{Survivor, Swamps};

	bool Send(WorkerOperation Operation, WorkerAuthority& Worker, u64 Snapshot = 0)
	{
		const auto Command = Host.NextCommand();
		if (!Command || Command->Operation != Operation)
		{
			return false;
		}
		const auto Applied = Worker.Apply(*Command, Snapshot);
		return Applied && Host.AcceptReply(Applied->Reply);
	}

	bool Start()
	{
		return Send(WorkerOperation::Activate, Source) && Host.Begin(Crossing, Swamps, Arrival);
	}

	bool Prepare()
	{
		return Start() && Send(WorkerOperation::Prepare, Target);
	}

	bool Fence()
	{
		return Prepare() && Send(WorkerOperation::Fence, Source, RetainedSnapshot);
	}
};

bool CheckWorkerProtocol()
{
	WorkerAuthority Worker(Survivor, Swamps);
	const MapLease Lease{Swamps, 8};
	const WorkerCommand Prepare{Survivor, Crossing, WorkerOperation::Prepare, Lease, Arrival, 0};
	const WorkerCommand Activate{Survivor, Crossing, WorkerOperation::Activate, Lease, Arrival, RetainedSnapshot};
	const WorkerCommand Fence{Survivor, Crossing + 1, WorkerOperation::Fence, Lease, 0, 0};

	auto WrongWorld = Prepare;
	++WrongWorld.Subject.World.WorldEpoch;
	auto WrongSession = Prepare;
	++WrongSession.Subject.World.ServerSession;
	auto WrongLife = Prepare;
	++WrongLife.Subject.Life;
	auto WrongIncarnation = Prepare;
	++WrongIncarnation.Lease.Worker.Incarnation;
	auto WrongMap = Prepare;
	++WrongMap.Lease.Worker.Map;
	auto WrongProfile = Prepare;
	++WrongProfile.Subject.Profile;
	bool Passed = true;
	for (const auto& Wrong : {WrongWorld, WrongSession, WrongLife, WrongIncarnation, WrongMap, WrongProfile})
	{
		Passed &= Expect("worker rejects a command for a different world, survivor or worker", !Worker.Apply(Wrong));
	}
	const auto Prepared = Worker.Apply(Prepare);
	Passed &= Expect("preparation reserves the requested arrival without granting simulation",
		Prepared && Prepared->Reply.Command == Prepare && Prepared->Reply.Accepted && !Prepared->LeaseChanged && !Worker.CanSimulate(Lease));
	const auto DuplicatePrepare = Worker.Apply(Prepare);
	Passed &= Expect("preparing the same arrival can be retried", DuplicatePrepare && !DuplicatePrepare->LeaseChanged);
	auto OtherArrival = Activate;
	++OtherArrival.Arrival;
	Passed &= Expect("an activation cannot change the reservation within the same lease", !Worker.Apply(OtherArrival));
	const auto Activated = Worker.Apply(Activate);
	Passed &= Expect("activation grants the exact lease once", Activated && Activated->LeaseChanged && Worker.CanSimulate(Lease));
	const auto DuplicateActivation = Worker.Apply(Activate);
	Passed &= Expect("replayed activation acknowledges without spawning twice", DuplicateActivation && !DuplicateActivation->LeaseChanged);
	Passed &= Expect("fencing requires an immutable snapshot", !Worker.Apply(Fence) && Worker.CanSimulate(Lease));
	const auto Fenced = Worker.Apply(Fence, InitialSnapshot);
	Passed &= Expect("a fence acknowledges only after revoking the source grant", Fenced && Fenced->LeaseChanged &&
		Fenced->Reply.FrozenSnapshot == InitialSnapshot && !Worker.CanSimulate(Lease));
	const auto DuplicateFence = Worker.Apply(Fence, RetainedSnapshot);
	Passed &= Expect("replayed fences return the original frozen snapshot", DuplicateFence && !DuplicateFence->LeaseChanged &&
		DuplicateFence->Reply.FrozenSnapshot == InitialSnapshot);
	Passed &= Expect("a delayed grant cannot revive a fenced lease", !Worker.Apply(Activate) && !Worker.CanSimulate(Lease));

	auto Restore = Activate;
	++Restore.Transfer;
	++Restore.Lease.Generation;
	Restore.Arrival = 0;
	const auto Restored = Worker.Apply(Restore);
	Passed &= Expect("a fresh grant can resume the same life", Restored && Restored->LeaseChanged && Worker.CanSimulate(Restore.Lease));
	const auto OldFence = Worker.Apply(Fence);
	Passed &= Expect("a delayed fence cannot revoke a replacement lease", (!OldFence || !OldFence->LeaseChanged) && Worker.CanSimulate(Restore.Lease));
	auto ReboundFence = Fence;
	ReboundFence.Lease = Restore.Lease;
	Passed &= Expect("a fence must belong to a later transfer than the current grant", !Worker.Apply(ReboundFence, InitialSnapshot) &&
		Worker.CanSimulate(Restore.Lease));
	return Passed;
}

bool CheckCommit()
{
	Session Run;
	Journal Store;
	const auto First = Run.Host.NextCommand();
	bool Passed = Expect("the initial survivor is granted only to the initial worker", First && First->Lease == InitialLease &&
		First->Snapshot == InitialSnapshot && Run.Send(WorkerOperation::Activate, Run.Source));
	Passed &= Expect("invalid or same-map transfers leave the initial lease in service", !Run.Host.Begin(0, Swamps, Arrival) &&
		!Run.Host.Begin(Crossing, {Cordon.Map, Cordon.Incarnation + 1}, Arrival) && !Run.Host.Begin(Crossing, {Swamps.Map, 0}, Arrival) &&
		!Run.Host.Begin(Crossing, Swamps, 0) && Run.Host.CanPublish(Survivor, InitialLease));
	Passed &= Expect("prepare leaves the source live and emits one retryable command", Run.Host.Begin(Crossing, Swamps, Arrival));
	const auto Prepare = Run.Host.NextCommand();
	if (!Expect("a transfer reserves the destination before fencing", Prepare && Prepare->Operation == WorkerOperation::Prepare &&
		Prepare->Lease.Worker == Swamps && Prepare->Lease.Generation > InitialLease.Generation))
	{
		return false;
	}
	Passed &= Expect("a second request cannot replace an in-flight transfer", !Run.Host.Begin(Crossing + 1, Swamps, Arrival) &&
		Run.Host.NextCommand() == Prepare && Run.Host.CanPublish(Survivor, InitialLease) && !Run.Host.CanPublish(Companion, InitialLease));
	Passed &= Expect("no durable write or destination simulation before preparation", !Run.Host.Commit(Journal::Write, &Store) &&
		Store.Writes == 0 && !Run.Target.CanSimulate(Prepare->Lease));
	const auto Ready = Run.Target.Apply(*Prepare);
	if (!Expect("worker prepares the real request", Ready.has_value()))
	{
		return false;
	}
	auto Wrong = Ready->Reply;
	++Wrong.Command.Transfer;
	Passed &= Expect("a stale receipt cannot fence the source", !Run.Host.AcceptReply(Wrong) && Run.Host.NextCommand() == Prepare);
	Wrong = Ready->Reply;
	++Wrong.Command.Arrival;
	Passed &= Expect("a receipt must echo the exact arrival", !Run.Host.AcceptReply(Wrong));
	Passed &= Expect("preparation leaves source publishing enabled until the source seals its last tick", Run.Host.AcceptReply(Ready->Reply) &&
		!Run.Host.AcceptReply(Ready->Reply) && Run.Host.CanPublish(Survivor, InitialLease) && Run.Source.CanSimulate(InitialLease) &&
		!Run.Host.CanPublish(Survivor, Prepare->Lease));
	const auto Fence = Run.Host.NextCommand();
	if (!Expect("only the source gets the fence", Fence && Fence->Operation == WorkerOperation::Fence && Fence->Lease == InitialLease))
	{
		return false;
	}
	Passed &= Expect("a fence receipt without a frozen snapshot cannot advance the transfer", !Run.Host.AcceptReply({*Fence, true, 0}));
	Passed &= Expect("fencing creates a window with no active worker", Run.Send(WorkerOperation::Fence, Run.Source, RetainedSnapshot) &&
		!Run.Host.NextCommand() && Run.Host.Phase() == TransferPhase::AwaitingCommit && Run.Host.CommittedMap() == Cordon.Map &&
		!Run.Source.CanSimulate(InitialLease) && !Run.Host.CanPublish(Survivor, InitialLease) && !Run.Target.CanSimulate(Prepare->Lease));
	Passed &= Expect("durable commit includes both owners and the frozen state", Run.Host.Commit(Journal::Write, &Store) && Store.Writes == 1 &&
		Store.Last && Store.Last->Subject == Survivor && Store.Last->Transfer == Crossing && Store.Last->Source == InitialLease &&
		Store.Last->Destination == Prepare->Lease && Store.Last->Snapshot == RetainedSnapshot && Store.Last->Arrival == Arrival);
	const auto Grant = Run.Host.NextCommand();
	Passed &= Expect("the destination receives the committed state once the recorded owner changes", Grant &&
		Grant->Lease == Prepare->Lease && Grant->Snapshot == RetainedSnapshot && Grant->Arrival == Arrival &&
		Run.Host.CommittedMap() == Swamps.Map && !Run.Host.CanPublish(Survivor, Prepare->Lease));
	Passed &= Expect("activation acknowledgement establishes destination publishing", Run.Send(WorkerOperation::Activate, Run.Target) &&
		Run.Host.CanPublish(Survivor, Prepare->Lease) && Run.Target.CanSimulate(Prepare->Lease) && !Run.Source.CanSimulate(InitialLease) &&
		!Run.Host.CanPublish(Survivor, InitialLease) && !Run.Host.Commit(Journal::Write, &Store) && Store.Writes == 1 &&
		!Run.Host.Begin(Crossing, Cordon, Arrival) && !Run.Host.NextCommand());
	return Passed;
}

bool CheckBeforeFence()
{
	bool Passed = true;
	for (const bool Stopped : {false, true})
	{
		Session Run;
		if (!Expect("initial worker starts before preparing destination", Run.Start()))
		{
			return false;
		}
		const auto Prepare = Run.Host.NextCommand();
		if (!Prepare)
		{
			return false;
		}
		const bool Aborted = Stopped ? Run.Host.WorkerStopped(Swamps) : Run.Host.AcceptReply({*Prepare, false, 0});
		Passed &= Expect("failed destination preparation keeps the original lease", Aborted && Run.Host.CommittedMap() == Cordon.Map &&
			Run.Host.CanPublish(Survivor, InitialLease) && Run.Source.CanSimulate(InitialLease) && !Run.Host.NextCommand());
		Passed &= Expect("a discarded transfer ID or late prepare receipt cannot reopen travel", !Run.Host.Begin(Crossing, Swamps, Arrival) &&
			!Run.Host.AcceptReply({*Prepare, true, 0}));
		Passed &= Expect("a new transfer can retry with a new worker incarnation", Run.Host.Begin(Crossing + 1, ReplacementSwamps, Arrival));
	}
	return Passed;
}

bool CheckRecoverSource()
{
	bool Passed = true;
	for (const bool FenceReceived : {false, true})
	{
		Session Run;
		if (!Expect("source loss fixture reaches fencing", Run.Prepare()))
		{
			return false;
		}
		const auto Fence = Run.Host.NextCommand();
		if (!Fence || (FenceReceived && !Run.Send(WorkerOperation::Fence, Run.Source, RetainedSnapshot)))
		{
			return false;
		}
		Passed &= Expect("confirmed source stop before commit keeps the source map", Run.Host.WorkerStopped(Cordon) &&
			!Run.Host.NextCommand() && Run.Host.Phase() == TransferPhase::WaitingForWorker && Run.Host.CommittedMap() == Cordon.Map);
		Passed &= Expect("recovery requires a fresh incarnation of the committed map", !Run.Host.RestoreOn(Cordon) &&
			!Run.Host.RestoreOn(Swamps) && Run.Host.RestoreOn(ReplacementCordon));
		const auto Replace = Run.Host.NextCommand();
		if (!Expect("source recovery uses the latest snapshot the coordinator actually received", Replace &&
			Replace->Lease.Worker == ReplacementCordon && Replace->Lease.Generation > InitialLease.Generation &&
			Replace->Snapshot == (FenceReceived ? RetainedSnapshot : InitialSnapshot) && Replace->Arrival == 0))
		{
			return false;
		}
		Passed &= Expect("a delayed fence acknowledgement and duplicate exit are ignored after rebinding", !Run.Host.AcceptReply({*Fence, true, RetainedSnapshot}) &&
			!Run.Host.WorkerStopped(Cordon) && Run.Host.NextCommand() == Replace);
		WorkerAuthority Worker(Survivor, ReplacementCordon);
		Passed &= Expect("one replacement source may publish, with the old lease fenced", Run.Send(WorkerOperation::Activate, Worker) &&
			Run.Host.CanPublish(Survivor, Replace->Lease) && !Run.Host.CanPublish(Survivor, InitialLease));
	}
	return Passed;
}

bool CheckAbortAfterFenceRequested()
{
	bool Passed = true;
	for (const bool WriteFails : {false, true})
	{
		Session Run;
		Journal Store;
		Store.Writable = false;
		if (!Expect("destination-loss fixture prepares the target", Run.Prepare()))
		{
			return false;
		}
		const auto Fence = Run.Host.NextCommand();
		if (!Fence)
		{
			return false;
		}
		if (!WriteFails)
		{
			Passed &= Expect("destination failure with a fence in flight waits for the original fence", Run.Host.WorkerStopped(Swamps) &&
				Run.Host.NextCommand() == Fence && Run.Host.CommittedMap() == Cordon.Map);
		}
		Passed &= Expect("the in-flight fence retains the stable source snapshot", Run.Send(WorkerOperation::Fence, Run.Source, RetainedSnapshot));
		if (WriteFails)
		{
			Passed &= Expect("a failed durable write leaves the committed map unchanged", !Run.Host.Commit(Journal::Write, &Store) &&
				Store.Writes == 1 && !Store.Last && Run.Host.CommittedMap() == Cordon.Map);
		}
		const auto Resume = Run.Host.NextCommand();
		Passed &= Expect("abort after fencing grants a fresh generation to the source with the frozen snapshot", Resume &&
			Resume->Lease.Worker == Cordon && Resume->Lease.Generation > InitialLease.Generation &&
			Resume->Snapshot == RetainedSnapshot && Resume->Arrival == 0 &&
			Run.Send(WorkerOperation::Activate, Run.Source) && Run.Source.CanSimulate(Resume->Lease) && !Run.Source.CanSimulate(InitialLease));
	}
	return Passed;
}

bool CheckDestinationLossBeforeCommit()
{
	Session Run;
	Journal Store;
	if (!Expect("loss before commit fixture fences the source", Run.Fence()))
	{
		return false;
	}
	const bool Aborted = Run.Host.WorkerStopped(Swamps);
	const auto Resume = Run.Host.NextCommand();
	return Expect("loss after a completed fence restores the source without writing a destination commit", Aborted && Resume &&
		Resume->Lease.Worker == Cordon && Resume->Snapshot == RetainedSnapshot && Resume->Arrival == 0 &&
		!Run.Host.Commit(Journal::Write, &Store) && Store.Writes == 0 && Run.Send(WorkerOperation::Activate, Run.Source));
}

bool CheckIndeterminateCommit()
{
	Session Run;
	if (!Run.Fence())
	{
		return false;
	}
	const auto Indeterminate = [](void*, const TransferCommit&) noexcept { return TransferWriteResult::Indeterminate; };
	return Expect("an indeterminate durable write can only recover from disk",
		!Run.Host.Commit(Indeterminate, nullptr) && Run.Host.Phase() == TransferPhase::RecoveryRequired &&
		!Run.Host.RecoveryState() && !Run.Host.NextCommand() && !Run.Host.WorkerStopped(Cordon) &&
		!Run.Host.RestoreOn({Cordon.Map, Cordon.Incarnation + 1}) &&
		!Run.Host.CanPublish(Survivor, InitialLease));
}

bool CheckFenceCheckpoint()
{
	Session Run;
	if (!Run.Prepare())
	{
		return false;
	}
	const auto Command = Run.Host.NextCommand();
	const auto Applied = Command ? Run.Source.Apply(*Command, RetainedSnapshot) : std::nullopt;
	if (!Applied)
	{
		return false;
	}
	auto Unmatched = Applied->Reply;
	++Unmatched.Command.Subject.Life;
	const TransferRecovery Expected{Survivor, Crossing, InitialLease, InitialLease.Generation + 1, 0, RetainedSnapshot};
	return Expect("only the outstanding fence stages a recoverable source record before ownership changes",
		!Run.Host.FenceRecovery(Unmatched) && Run.Host.FenceRecovery(Applied->Reply) == Expected &&
		Run.Host.NextCommand() == Command && Run.Host.AcceptReply(Applied->Reply) &&
		Run.Host.RecoveryState() == Expected);
}

bool CheckAfterCommit()
{
	for (const bool GrantDelivered : {false, true})
	{
		Session Run;
		Journal Store;
		if (!Expect("destination-loss fixture commits the transfer", Run.Fence() && Run.Host.Commit(Journal::Write, &Store)))
		{
			return false;
		}
		const auto FirstGrant = Run.Host.NextCommand();
		if (!FirstGrant)
		{
			return false;
		}
		std::optional<WorkerApplication> StaleReply;
		if (GrantDelivered)
		{
			StaleReply = Run.Target.Apply(*FirstGrant);
			if (!Expect("destination may have activated even though its acknowledgement was lost", StaleReply && StaleReply->LeaseChanged))
			{
				return false;
			}
		}
		if (!Expect("only the destination can recover a committed transfer", !Run.Host.WorkerStopped(Cordon) && Run.Host.WorkerStopped(Swamps) &&
			!Run.Host.RestoreOn(ReplacementCordon) && Run.Host.RestoreOn(ReplacementSwamps) && Run.Host.CommittedMap() == Swamps.Map))
		{
			return false;
		}
		const auto Retry = Run.Host.NextCommand();
		WorkerAuthority Worker(Survivor, ReplacementSwamps);
		if (!Expect("replacement rejects messages for the stopped incarnation and retains the committed snapshot and arrival", Retry &&
			Retry->Lease.Worker == ReplacementSwamps && Retry->Lease.Generation > FirstGrant->Lease.Generation &&
			Retry->Snapshot == RetainedSnapshot && Retry->Arrival == Arrival && !Worker.Apply(*FirstGrant) &&
			(!StaleReply || !Run.Host.AcceptReply(StaleReply->Reply)) && Run.Send(WorkerOperation::Activate, Worker) &&
			Run.Host.CanPublish(Survivor, Retry->Lease) && !Run.Host.CanPublish(Survivor, FirstGrant->Lease) && Store.Writes == 1))
		{
			return false;
		}
	}
	return true;
}
bool CheckOtherSurvivorAndReturn()
{
	Session Run;
	MapTransfer Partner(Companion, InitialLease, InitialSnapshot);
	WorkerAuthority PartnerWorker(Companion, Cordon);
	const auto PartnerGrant = Partner.NextCommand();
	if (!Expect("two survivors can use the same worker without sharing a lease record", PartnerGrant.has_value()))
	{
		return false;
	}
	const auto PartnerAck = PartnerWorker.Apply(*PartnerGrant);
	if (!PartnerAck || !Partner.AcceptReply(PartnerAck->Reply))
	{
		return false;
	}
	Journal Store;
	if (!Expect("the traveller can depart while the other survivor remains active", Run.Fence() &&
		Partner.CanPublish(Companion, InitialLease) && PartnerWorker.CanSimulate(InitialLease) &&
		Run.Host.Commit(Journal::Write, &Store) && Run.Send(WorkerOperation::Activate, Run.Target)))
	{
		return false;
	}
	const auto First = Store.Last;
	constexpr u64 DestinationSnapshot = 83;
	if (!Expect("a second transfer returns the same survivor to its original map", First && Run.Host.Begin(Crossing + 1, Cordon, Arrival) &&
		Run.Send(WorkerOperation::Prepare, Run.Source) && Run.Send(WorkerOperation::Fence, Run.Target, DestinationSnapshot) &&
		Run.Host.Commit(Journal::Write, &Store) && Run.Send(WorkerOperation::Activate, Run.Source)))
	{
		return false;
	}
	return Expect("round trip continues under a new generation and preserves the other survivor", Store.Last &&
		Store.Last->Source == First->Destination && Store.Last->Destination.Generation > First->Destination.Generation &&
		Store.Last->Snapshot == DestinationSnapshot && Run.Host.CanPublish(Survivor, Store.Last->Destination) &&
		!Run.Target.CanSimulate(First->Destination) && !Run.Source.CanSimulate(InitialLease) && Partner.CanPublish(Companion, InitialLease));
}

bool CheckInvalidAndExhaustedGenerations()
{
	const MapTransfer Unbound({}, InitialLease, InitialSnapshot);
	const MapTransfer NoSnapshot(Survivor, InitialLease, 0);
	bool Passed = Expect("invalid initial state cannot issue a grant", Unbound.Phase() == TransferPhase::Invalid &&
		!Unbound.NextCommand() && NoSnapshot.Phase() == TransferPhase::Invalid && !NoSnapshot.NextCommand());
	const MapLease Last{Cordon, std::numeric_limits<u64>::max()};
	MapTransfer Exhausted(Survivor, Last, InitialSnapshot);
	const auto Grant = Exhausted.NextCommand();
	if (!Grant)
	{
		return false;
	}
	Passed &= Expect("generation exhaustion never wraps into an old grant", Exhausted.AcceptReply({*Grant, true, 0}) &&
		!Exhausted.Begin(Crossing, Swamps, Arrival) && Exhausted.CanPublish(Survivor, Last) &&
		Exhausted.WorkerStopped(Cordon) && !Exhausted.RestoreOn(ReplacementCordon) && !Exhausted.NextCommand());
	return Passed;
}

}

bool RunWorker()
{
	if (!CheckWorkerProtocol())
	{
		return false;
	}
	std::puts("Co-op map-worker protocol checks passed");
	return true;
}

bool RunTransfer()
{
	bool Passed = CheckCommit();
	Passed &= CheckBeforeFence();
	Passed &= CheckRecoverSource();
	Passed &= CheckAbortAfterFenceRequested();
	Passed &= CheckDestinationLossBeforeCommit();
	Passed &= CheckIndeterminateCommit();
	Passed &= CheckFenceCheckpoint();
	Passed &= CheckAfterCommit();
	Passed &= CheckOtherSurvivorAndReturn();
	Passed &= CheckInvalidAndExhaustedGenerations();
	if (Passed)
	{
		std::puts("Co-op cross-map transfer checks passed");
	}
	return Passed;
}
}

