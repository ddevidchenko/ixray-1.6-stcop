#include "CoopMapTransfer.h"

#include <limits>

namespace Multiplayer::Coop
{
namespace
{
constexpr u64 MaxGeneration = std::numeric_limits<u64>::max();
}

bool TransferSubject::IsBound() const noexcept
{
	return World.ServerSession != 0 && World.WorldEpoch != 0 && Profile != 0 && Life != 0;
}

WorkerAuthority::WorkerAuthority(TransferSubject Subject, MapWorker Worker) noexcept : Subject(Subject), Worker(Worker)
{
}

std::optional<WorkerApplication> WorkerAuthority::Preview(const WorkerCommand& Command, u64 FrozenSnapshot) const noexcept
{
	if (!Subject.IsBound() || Subject != Command.Subject || !Worker.Incarnation || Worker != Command.Lease.Worker || !Command.Lease.Generation)
	{
		return {};
	}

	const u64 Generation = Command.Lease.Generation;
	switch (Command.Operation)
	{
	case WorkerOperation::Prepare:
		if (!Command.Transfer || !Command.Arrival || Command.Snapshot || FrozenSnapshot || Active || Generation <= LastGrantedGeneration ||
			(Prepared && (Generation < Prepared->Lease.Generation || (Generation == Prepared->Lease.Generation && *Prepared != Command))))
		{
			return {};
		}
		return WorkerApplication{{Command, true, 0}, false};
	case WorkerOperation::Fence:
		if (!Command.Transfer || Command.Arrival || Command.Snapshot)
		{
			return {};
		}
		if (LastFence && LastFence->Command == Command)
		{
			return WorkerApplication{*LastFence, false};
		}
		if (!Active || Active->Lease != Command.Lease || Command.Transfer <= Active->Transfer || !FrozenSnapshot)
		{
			return {};
		}
		return WorkerApplication{{Command, true, FrozenSnapshot}, true};
	case WorkerOperation::Activate:
		if (!Command.Snapshot || FrozenSnapshot || (!Command.Transfer && Command.Arrival))
		{
			return {};
		}
		if (Active && *Active == Command)
		{
			return WorkerApplication{{Command, true, 0}, false};
		}
		if (Active || Generation <= LastGrantedGeneration || (Prepared && (Generation < Prepared->Lease.Generation ||
			(Generation == Prepared->Lease.Generation && (Prepared->Transfer != Command.Transfer || Prepared->Arrival != Command.Arrival)))))
		{
			return {};
		}
		return WorkerApplication{{Command, true, 0}, true};
	}
	return {};
}

std::optional<WorkerApplication> WorkerAuthority::Apply(const WorkerCommand& Command, u64 FrozenSnapshot) noexcept
{
	const auto Result = Preview(Command, FrozenSnapshot);
	if (!Result)
	{
		return {};
	}
	switch (Command.Operation)
	{
	case WorkerOperation::Prepare:
		Prepared = Command;
		break;
	case WorkerOperation::Fence:
		if (Result->LeaseChanged)
		{
			Active.reset();
			LastFence = Result->Reply;
		}
		break;
	case WorkerOperation::Activate:
		if (Result->LeaseChanged)
		{
			Prepared.reset();
			Active = Command;
			LastGrantedGeneration = Command.Lease.Generation;
		}
		break;
	}
	return Result;
}

bool WorkerAuthority::CanSimulate(const MapLease& Lease) const noexcept
{
	return Active && Active->Lease == Lease;
}

MapTransfer::MapTransfer(TransferSubject Subject, MapLease InitialLease, u64 InitialSnapshot) noexcept
	: Subject(Subject), Owner(InitialLease), Snapshot(InitialSnapshot), LastGeneration(InitialLease.Generation),
	State(Subject.IsBound() && InitialLease.Worker.Incarnation && InitialLease.Generation && InitialSnapshot ? TransferPhase::Activating : TransferPhase::Invalid)
{
}

bool TransferRecovery::IsValid() const noexcept
{
	return Subject.IsBound() && Owner.Worker.Incarnation && Owner.Generation &&
		LastGeneration >= Owner.Generation && Snapshot && (Transfer || !Arrival);
}

MapTransfer::MapTransfer(const TransferRecovery& Saved) noexcept
	: Subject(Saved.Subject), Owner(Saved.Owner), Snapshot(Saved.Snapshot), LastGeneration(Saved.LastGeneration),
	LastTransfer(Saved.Transfer), Arrival(Saved.Arrival),
	State(Saved.IsValid() ? TransferPhase::WaitingForWorker : TransferPhase::Invalid)
{
}

std::optional<TransferRecovery> MapTransfer::RecoveryState() const noexcept
{
	if (State == TransferPhase::Invalid || State == TransferPhase::RecoveryRequired)
	{
		return {};
	}
	return TransferRecovery{Subject, LastTransfer, Owner, LastGeneration, Arrival, Snapshot};
}

std::optional<TransferRecovery> MapTransfer::FenceRecovery(const WorkerReply& Reply) const noexcept
{
	if (State != TransferPhase::Fencing || NextCommand() != Reply.Command || !Reply.Accepted || !Reply.FrozenSnapshot)
	{
		return {};
	}
	return TransferRecovery{Subject, LastTransfer, Owner, LastGeneration, 0, Reply.FrozenSnapshot};
}

std::optional<WorkerCommand> MapTransfer::NextCommand() const noexcept
{
	switch (State)
	{
	case TransferPhase::Preparing:
		return WorkerCommand{Subject, LastTransfer, WorkerOperation::Prepare, Candidate->Lease, Candidate->Arrival, 0};
	case TransferPhase::Fencing:
		return WorkerCommand{Subject, LastTransfer, WorkerOperation::Fence, Owner, 0, 0};
	case TransferPhase::Activating:
		return WorkerCommand{Subject, LastTransfer, WorkerOperation::Activate, Owner, Arrival, Snapshot};
	default:
		return {};
	}
}

bool MapTransfer::Begin(u64 Transfer, MapWorker DestinationWorker, u32 ArrivalPoint) noexcept
{
	if (State != TransferPhase::Active || Transfer <= LastTransfer || !DestinationWorker.Incarnation ||
		DestinationWorker.Map == Owner.Worker.Map || !ArrivalPoint || LastGeneration == MaxGeneration)
	{
		return false;
	}
	Candidate = Destination{{DestinationWorker, ++LastGeneration}, ArrivalPoint};
	LastTransfer = Transfer;
	State = TransferPhase::Preparing;
	return true;
}

bool MapTransfer::AcceptReply(const WorkerReply& Reply) noexcept
{
	if (State == TransferPhase::Fencing)
	{
		if (NextCommand() == Reply.Command && !Reply.Accepted && !Reply.FrozenSnapshot)
		{
			Candidate.reset();
			State = TransferPhase::Active;
			return true;
		}
		const auto Frozen = FenceRecovery(Reply);
		if (!Frozen)
		{
			return false;
		}
		Snapshot = Frozen->Snapshot;
		Arrival = Frozen->Arrival;
		if (Candidate)
		{
			State = TransferPhase::AwaitingCommit;
		}
		else
		{
			ResumeSource();
		}
		return true;
	}
	if (NextCommand() != Reply.Command || Reply.FrozenSnapshot)
	{
		return false;
	}
	if (State == TransferPhase::Preparing)
	{
		if (Reply.Accepted)
		{
			State = TransferPhase::Fencing;
		}
		else
		{
			Candidate.reset();
			State = TransferPhase::Active;
		}
		return true;
	}
	if (!Reply.Accepted)
	{
		return false;
	}
	State = TransferPhase::Active;
	return true;
}

bool MapTransfer::Commit(StoreCommit Write, void* Context) noexcept
{
	if (State != TransferPhase::AwaitingCommit || !Write)
	{
		return false;
	}
	const TransferCommit Record{Subject, LastTransfer, Owner, Candidate->Lease, Candidate->Arrival, Snapshot};
	switch (Write(Context, Record))
	{
	case TransferWriteResult::Unchanged:
		ResumeSource();
		return false;
	case TransferWriteResult::Indeterminate:
		Candidate.reset();
		State = TransferPhase::RecoveryRequired;
		return false;
	case TransferWriteResult::Stored:
		break;
	}
	Owner = Record.Destination;
	Arrival = Record.Arrival;
	Candidate.reset();
	State = TransferPhase::Activating;
	return true;
}

bool MapTransfer::WorkerStopped(MapWorker Stopped) noexcept
{
	if (State == TransferPhase::Invalid || State == TransferPhase::WaitingForWorker || State == TransferPhase::RecoveryRequired)
	{
		return false;
	}
	if (Stopped == Owner.Worker)
	{
		Candidate.reset();
		State = TransferPhase::WaitingForWorker;
		return true;
	}
	if (!Candidate || Stopped != Candidate->Lease.Worker)
	{
		return false;
	}
	Candidate.reset();
	if (State == TransferPhase::Preparing)
	{
		State = TransferPhase::Active;
	}
	else if (State == TransferPhase::AwaitingCommit)
	{
		ResumeSource();
	}
	// Once a fence has been requested, finish it before issuing a fresh lease to the source.
	return true;
}

bool MapTransfer::RestoreOn(MapWorker Replacement) noexcept
{
	return State == TransferPhase::WaitingForWorker && Replacement.Map == Owner.Worker.Map &&
		Replacement.Incarnation > Owner.Worker.Incarnation && ActivateOn(Replacement);
}

bool MapTransfer::CanPublish(TransferSubject SendingSubject, MapLease SendingLease) const noexcept
{
	const bool OwnsSimulation = State == TransferPhase::Active || State == TransferPhase::Preparing || State == TransferPhase::Fencing;
	return OwnsSimulation && Subject == SendingSubject && Owner == SendingLease;
}

bool MapTransfer::ActivateOn(MapWorker Worker) noexcept
{
	if (LastGeneration == MaxGeneration)
	{
		return false;
	}
	Owner = {Worker, ++LastGeneration};
	State = TransferPhase::Activating;
	return true;
}

void MapTransfer::ResumeSource() noexcept
{
	Candidate.reset();
	State = TransferPhase::WaitingForWorker;
	(void)ActivateOn(Owner.Worker);
}
}

