#pragma once

#include "CoopMapMessages.h"
#include "CoopWorkerMapGameplay.h"
#include "ReliableSendQueue.h"
#include "SnapshotSendQueue.h"

#include <memory>

namespace Multiplayer::Coop
{
class IMapReplicationTransport
{
public:
	virtual ~IMapReplicationTransport() = default;
	virtual ReliableSendAttempt SendReliable(TransportPeer, xr_span<const u8>) noexcept = 0;
	// Submits an unreliable live frame: a snapshot batch or a survivor's view cues.
	virtual SnapshotSendAttempt SendSnapshot(TransportPeer, xr_span<const u8>) noexcept = 0;
	virtual void ClosePeer(TransportPeer) noexcept = 0;
};

// One serialized host lane owns map publication, peer joins and input routing.
class MapReplicationSession
{
public:
	// The coordinator's map name and version outlive the session.
	MapReplicationSession(WorldIdentity World, MapWorker Worker, xr_string_view Map, xr_string_view Version) noexcept;
	~MapReplicationSession();
	MapReplicationSession(const MapReplicationSession&) = delete;
	MapReplicationSession& operator=(const MapReplicationSession&) = delete;

	[[nodiscard]] bool Admit(TransportPeer Peer, const LanGrant&, EntityRef Body, u64 Now) noexcept;
	void Disconnect(TransportPeer Peer) noexcept;
	void ClosePeers(IMapReplicationTransport&) noexcept;
	void Receive(TransportPeer Peer, xr_span<const u8> Packet, u64 Now) noexcept;
	[[nodiscard]] bool Publish(const Ipc::MapGameplayReply&, u64 Now) noexcept;
	void Pump(IMapReplicationTransport&, u64 Now) noexcept;

	[[nodiscard]] bool HasPeers() const noexcept;
	[[nodiscard]] bool CanTravel(const Ipc::MapActor&) const noexcept;
	[[nodiscard]] std::optional<Ipc::GameplayRequest> BeginInputBind(u32 RequestId) noexcept;
	void CompleteInputBind(const Ipc::GameplayReply&) noexcept;
	[[nodiscard]] std::optional<Ipc::GameplayRequest> BeginOwnerInventory(u32 RequestId, u64 Now) noexcept;
	void CompleteOwnerInventory(Ipc::GameplayReply&&) noexcept;
	[[nodiscard]] std::size_t TakeInputs(xr_span<Ipc::MapGameplayInput>) noexcept;
	[[nodiscard]] std::size_t TakeActions(xr_span<Ipc::MapActionInput>) noexcept;
	[[nodiscard]] std::size_t ActionReceipts(xr_span<Ipc::MapActionReceipt>) const noexcept;

private:
	struct MapImage
	{
		struct OwnerState
		{
			Ipc::MapActor Actor;
			std::optional<f32> Health;
			std::optional<SurvivorConditions> Conditions;
			std::optional<SurvivorEquipment> Equipment;
		};

		u32 Tick;
		u8 SurvivorCount;
		u8 PublicCount = 0;
		xr_array<OwnerState, Ipc::MaxWorkerSurvivors> Survivors{};
		xr_array<Wire::CombatantSnapshot, MaxCombatants> Records{};

		[[nodiscard]] xr_span<const Wire::CombatantSnapshot> Roster() const noexcept { return xr_span(Records).first(PublicCount); }
		[[nodiscard]] xr_span<const OwnerState> Owners() const noexcept { return xr_span(Survivors).first(SurvivorCount); }
		[[nodiscard]] const OwnerState* FindSurvivor(const Ipc::MapActor&) const noexcept;
		[[nodiscard]] bool Contains(const Ipc::MapActor& Actor) const noexcept { return FindSurvivor(Actor) != nullptr; }
		[[nodiscard]] const Wire::CombatantSnapshot* FindPublic(EntityRef) const noexcept;
	};
	struct Peer;
	[[nodiscard]] Peer* Find(TransportPeer) noexcept;
	void PublishMembership(const Wire::CombatantSnapshot&, u32 Tick, bool Spawn) noexcept;

	WorldIdentity World;
	MapWorker Worker;
	xr_string_view Map;
	xr_string_view Version;
	xr_array<std::unique_ptr<Peer>, MaxLanSurvivors> Peers;
	std::optional<MapImage> Image;
	u64 EventId = 0;
	u32 LastBaseline = 0;
	std::size_t InventoryCursor = 0;
	u64 NextInventoryRead = 0;
};
}
