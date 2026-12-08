#pragma once

#include "CoopActorControls.h"
#include "CombatantBaselineImport.h"
#include "CombatantBarrierApply.h"
#include "ReplicaSnapshotQueue.h"
#include "../../xrNetServer/Multiplayer/CoopMapMessages.h"
#include "../../xrNetServer/Multiplayer/ReliableSendQueue.h"
#include "../../xrNetServer/Multiplayer/CoopViewCue.h"
#include "../../xrNetServer/Multiplayer/CoopHealthMessage.h"
#include "../../xrNetServer/Multiplayer/CoopConditionMessage.h"
#include "../../xrNetServer/Multiplayer/CoopEquipmentMessage.h"
#include "../../xrNetServer/Multiplayer/CoopOwnerInventory.h"

#include <memory>

namespace Multiplayer::Coop
{
struct RenderedCoopJoin
{
	u32 IPv4 = 0;
	u16 Port = 0;
	LanJoinKey Key{};
	Wire::CompatibilityId Content{};
};

[[nodiscard]] std::optional<RenderedCoopJoin> ParseRenderedCoopJoin(xr_string_view Options) noexcept;

class ICoopRenderedWorld
{
public:
	virtual ~ICoopRenderedWorld() = default;
	virtual bool OpenMap(const LanMapAssignment&) noexcept = 0;
	virtual void CloseMap() noexcept = 0;
	virtual bool ApplyRoster(xr_span<const Wire::CombatantSnapshot>, bool Initial) noexcept = 0;
	virtual bool Spawn(const Wire::CombatantSnapshot&) noexcept = 0;
	virtual bool Retire(EntityRef) noexcept = 0;
	virtual bool ApplyPose(const Wire::SnapshotBatchHeader&, const Wire::CombatantSnapshot&) noexcept = 0;
	virtual bool EnableControls(ActorAssignment, JoinBarrier, const ClientCatchUp&) noexcept = 0;
	// Plays the monster view effects the controlled body felt on the worker. Cues are lossy and cosmetic.
	virtual void PresentViewCues(EntityRef Body, const ViewCues&) noexcept = 0;
};

class ICoopClientPackets
{
public:
	virtual ~ICoopClientPackets() = default;
	virtual ReliableSendAttempt SendControl(xr_span<const u8>) noexcept = 0;
	virtual ReliableSendAttempt SendCommand(xr_span<const u8>) noexcept = 0;
};

enum class RenderedCoopState { Idle, AwaitingAssignment, LoadingMap, Synchronizing, AwaitingConfirmation, Active, Closed, Failed };

// Call on the session owner lane. Load pending maps outside packet callbacks. The world outlives the session.
class RenderedCoopSession : private ICombatantBaselineApplier, private ICombatantBarrierApplier,
	private IClientCatchUpApplier, private ICombatantReplicaApplier
{
public:
	explicit RenderedCoopSession(ICoopRenderedWorld& World) noexcept;
	~RenderedCoopSession();

	[[nodiscard]] bool Start(const LanJoinKey&, u64 Now, const Wire::CompatibilityId& Content = {}) noexcept;
	[[nodiscard]] bool Receive(xr_span<const u8> Packet, u64 Now) noexcept;
	[[nodiscard]] bool LoadPendingMap(u64 Now) noexcept;
	[[nodiscard]] bool PumpOutput(ICoopClientPackets&, u64 Now) noexcept;
	[[nodiscard]] bool SendInput(ICoopClientPackets&, const CapturedActorInput&) noexcept;
	// Release native presentation outside the transport callback, including on failure.
	void Close() noexcept;

	[[nodiscard]] RenderedCoopState State() const noexcept { return Phase; }
	[[nodiscard]] std::optional<Wire::AdmissionRejectReason> Rejection() const noexcept { return RejectedByHost; }
	[[nodiscard]] std::optional<f32> OwnHealth() const noexcept;
	[[nodiscard]] std::optional<SurvivorConditions> OwnConditions() const noexcept;
	[[nodiscard]] std::optional<SurvivorEquipment> OwnEquipment() const noexcept;
	[[nodiscard]] const OwnerInventoryRevision* OwnInventory() const noexcept;
	[[nodiscard]] bool HasPendingMap() const noexcept { return Phase == RenderedCoopState::LoadingMap; }
	[[nodiscard]] bool HasMap() const noexcept { return MapOpen; }
	[[nodiscard]] const ClientCatchUp* CatchUpState() const noexcept { return CatchUp ? &*CatchUp : nullptr; }

private:
	bool ApplyBaseline(const CombatantBaseline&) noexcept override;
	bool ApplyBarrier(const CombatantBarrierSnapshot&) noexcept override;
	bool ApplyEvent(const CatchUpEvent&) noexcept override;
	bool ApplyBarrier(JoinIdentity, JoinBarrier) noexcept override { return false; }
	bool ApplySnapshot(const Wire::SnapshotBatchHeader&, const Wire::HumanCombatantSnapshot&) noexcept override;
	bool ApplySnapshot(const Wire::SnapshotBatchHeader&, const Wire::StalkerCombatantSnapshot&) noexcept override;
	bool ApplySnapshot(const Wire::SnapshotBatchHeader&, const Wire::MutantCombatantSnapshot&) noexcept override;

	[[nodiscard]] bool StageAssignment(xr_span<const u8>, u64 Now) noexcept;
	[[nodiscard]] bool OwnBodyIsCurrent() const noexcept;
	[[nodiscard]] bool IsCurrentOwnerSample(EntityRef Body, u32 Tick) const noexcept;
	void ReleaseMap() noexcept;
	[[nodiscard]] bool HandleBaseline(Wire::MessageType, xr_span<const u8>) noexcept;
	[[nodiscard]] bool HandleBarrier(Wire::MessageType, xr_span<const u8>, u64 Now) noexcept;
	[[nodiscard]] bool HandleEvent(xr_span<const u8>) noexcept;
	[[nodiscard]] bool HandleConfirmation(xr_span<const u8>) noexcept;
	[[nodiscard]] bool HasControlledActor(xr_span<const Wire::CombatantSnapshot>) const noexcept;
	[[nodiscard]] bool Queue(xr_span<const u8>, u64 Now) noexcept;
	[[nodiscard]] bool Fail() noexcept;

	ICoopRenderedWorld& World;
	RenderedCoopState Phase = RenderedCoopState::Idle;
	std::optional<Wire::AdmissionRejectReason> RejectedByHost;
	bool MapOpen = false;
	u64 Deadline = 0;
	u32 Sequence = 1;
	TransferSubject Survivor{};
	ActorAssignment Target{};
	xr_array<u8, Wire::MaxMessageSize> PendingMapBytes;
	std::size_t PendingMapSize = 0;
	ParticipantId LocalParticipant{};
	std::optional<BaselineBoundary> Boundary;
	std::optional<JoinBarrier> SelectedBarrier;
	std::optional<Wire::CoopPlayerHealth> Health;
	std::optional<Wire::CoopPlayerConditions> Conditions;
	std::optional<Wire::CoopPlayerEquipment> Equipment;
	OwnerInventoryReceiver Inventory;
	xr_array<ReliableSendQueue::Slot, 1> ControlSlots;
	ReliableSendQueue Control;
	xr_array<u8, MaxCombatantBaselineBytes> BaselineBytes;
	xr_array<u8, MaxCombatantBaselineBytes> BarrierBytes;
	BaselineStagingBudget Budget;
	std::optional<BaselineStaging> BaselineStage;
	std::optional<CombatantBarrierStaging> BarrierStage;
	std::unique_ptr<RetiredCombatantGenerations> Retirement;
	std::optional<CombatantReplicas> Replicas;
	std::optional<ClientCatchUp> CatchUp;
	std::optional<ReplicaSnapshotQueue> Snapshots;
};
}
