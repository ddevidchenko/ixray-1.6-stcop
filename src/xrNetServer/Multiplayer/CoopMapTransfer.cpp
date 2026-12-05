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

MapTransfer::MapTransfer(const TransferRecovery& Saved) noexcept
	: MapTransfer(Saved.Subject, Saved.Owner, Saved.Snapshot)
{
	State = TransferPhase::Invalid;
}

std::optional<TransferRecovery> MapTransfer::RecoveryState() const noexcept { return {}; }
std::optional<TransferRecovery> MapTransfer::FenceRecovery(const WorkerReply&) const noexcept { return {}; }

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
	const auto Command = NextCommand();
	if (!Command || *Command != Reply.Command)
	{
		return false;
	}
	if (State == TransferPhase::Fencing)
	{
		if (!Reply.Accepted || !Reply.FrozenSnapshot)
		{
			return false;
		}
		Snapshot = Reply.FrozenSnapshot;
		Arrival = 0; // The frozen checkpoint is already located on the committed source map.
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
	if (Reply.FrozenSnapshot)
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
	if (!Write(Context, Record))
	{
		ResumeSource();
		return false;
	}
	Owner = Record.Destination;
	Arrival = Record.Arrival;
	Candidate.reset();
	State = TransferPhase::Activating;
	return true;
}

bool MapTransfer::WorkerStopped(MapWorker Stopped) noexcept
{
	if (State == TransferPhase::Invalid || State == TransferPhase::WaitingForWorker)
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

