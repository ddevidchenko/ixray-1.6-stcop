#pragma once

#include "CombatantIdentity.h"

#include <optional>

namespace Multiplayer::Coop
{
struct TransferSubject
{
	WorldIdentity World;
	u64 Profile = 0;
	u32 Life = 0;

	[[nodiscard]] bool IsBound() const noexcept;
	bool operator==(const TransferSubject&) const = default;
};

struct MapWorker
{
	u32 Map = 0;
	u64 Incarnation = 0;

	bool operator==(const MapWorker&) const = default;
};

struct MapLease
{
	MapWorker Worker;
	u64 Generation = 0;

	bool operator==(const MapLease&) const = default;
};

enum class WorkerOperation
{
	Prepare,
	Fence,
	Activate
};

struct WorkerCommand
{
	TransferSubject Subject;
	u64 Transfer = 0;
	WorkerOperation Operation = WorkerOperation::Prepare;
	MapLease Lease;
	u32 Arrival = 0;
	u64 Snapshot = 0;

	bool operator==(const WorkerCommand&) const = default;
};

struct WorkerReply
{
	WorkerCommand Command;
	bool Accepted = false;
	u64 FrozenSnapshot = 0;
	std::optional<EntityRef> Body{};
};

struct WorkerApplication
{
	WorkerReply Reply;
	bool LeaseChanged = false;
};

// Each record belongs to one survivor life. Call on the worker's simulation lane.
class WorkerAuthority
{
public:
	WorkerAuthority(TransferSubject Subject, MapWorker Worker) noexcept;
	WorkerAuthority(const WorkerAuthority&) = delete;
	WorkerAuthority& operator=(const WorkerAuthority&) = delete;

	// The adapter checks destination readiness before accepting Prepare and retains the
	// immutable source snapshot before applying Fence. Send the reply after applying the result.
	[[nodiscard]] std::optional<WorkerApplication> Preview(const WorkerCommand& Command, u64 FrozenSnapshot = 0) const noexcept;
	[[nodiscard]] std::optional<WorkerApplication> Apply(const WorkerCommand& Command, u64 FrozenSnapshot = 0) noexcept;
	[[nodiscard]] bool CanSimulate(const MapLease& Lease) const noexcept;
	[[nodiscard]] std::optional<MapLease> ActiveLease() const noexcept { return Active ? std::optional(Active->Lease) : std::nullopt; }

private:
	TransferSubject Subject;
	MapWorker Worker;
	u64 LastGrantedGeneration = 0;
	std::optional<WorkerCommand> Prepared;
	std::optional<WorkerCommand> Active;
	std::optional<WorkerReply> LastFence;
};

struct TransferCommit
{
	TransferSubject Subject;
	u64 Transfer = 0;
	MapLease Source;
	MapLease Destination;
	u32 Arrival = 0;
	u64 Snapshot = 0;
	bool operator==(const TransferCommit&) const = default;
};

struct TransferRecovery
{
	TransferSubject Subject;
	u64 Transfer = 0;
	MapLease Owner;
	u64 LastGeneration = 0;
	u32 Arrival = 0;
	u64 Snapshot = 0;
	[[nodiscard]] bool IsValid() const noexcept;
	bool operator==(const TransferRecovery&) const = default;
};

enum class TransferWriteResult { Stored, Unchanged, Indeterminate };

enum class TransferPhase
{
	Invalid,
	Active,
	Preparing,
	Fencing,
	AwaitingCommit,
	Activating,
	WaitingForWorker,
	RecoveryRequired
};

// One record per survivor life on the serialized coordinator lane.
class MapTransfer
{
public:
	// Report Stored only after the commit is durable. An indeterminate write
	// requires reloading the journal before either side can activate.
	using StoreCommit = TransferWriteResult (*)(void*, const TransferCommit&) noexcept;

	MapTransfer(TransferSubject Subject, MapLease InitialLease, u64 InitialSnapshot) noexcept;
	explicit MapTransfer(const TransferRecovery& Saved) noexcept;
	MapTransfer(const MapTransfer&) = delete;
	MapTransfer& operator=(const MapTransfer&) = delete;

	[[nodiscard]] std::optional<WorkerCommand> NextCommand() const noexcept;
	[[nodiscard]] std::optional<TransferRecovery> RecoveryState() const noexcept;
	[[nodiscard]] std::optional<TransferRecovery> FenceRecovery(const WorkerReply& Reply) const noexcept;
	// Destination is selected by the coordinator from its live worker roster.
	[[nodiscard]] bool Begin(u64 Transfer, MapWorker Destination, u32 Arrival) noexcept;
	[[nodiscard]] bool AcceptReply(const WorkerReply& Reply) noexcept;
	[[nodiscard]] bool Commit(StoreCommit Write, void* Context) noexcept;
	// Report confirmed process termination. Silence and delayed receipts are not proof of termination.
	[[nodiscard]] bool WorkerStopped(MapWorker Stopped) noexcept;
	[[nodiscard]] bool RestoreOn(MapWorker Replacement) noexcept;
	[[nodiscard]] bool CanPublish(TransferSubject SendingSubject, MapLease SendingLease) const noexcept;
	[[nodiscard]] std::optional<MapWorker> DestinationWorker() const noexcept { return Candidate ? std::optional(Candidate->Lease.Worker) : std::nullopt; }
	[[nodiscard]] TransferPhase Phase() const noexcept { return State; }
	[[nodiscard]] u32 CommittedMap() const noexcept { return Owner.Worker.Map; }

private:
	struct Destination
	{
		MapLease Lease;
		u32 Arrival;
	};

	[[nodiscard]] bool ActivateOn(MapWorker Worker) noexcept;
	void ResumeSource() noexcept;

	TransferSubject Subject;
	MapLease Owner;
	u64 Snapshot;
	u64 LastGeneration;
	u64 LastTransfer = 0;
	u32 Arrival = 0;
	TransferPhase State;
	std::optional<Destination> Candidate;
};
}

