#pragma once

#include "Multiplayer/CoopRenderedSession.h"
#include "../xrNetServer/CoopClientTransport.h"

class CLevel;

class CoopLanClient final : private Multiplayer::Coop::ICoopRenderedWorld, private Multiplayer::Coop::ICoopClientPackets
{
public:
	explicit CoopLanClient(CLevel& Level) noexcept;
	~CoopLanClient() override;
	[[nodiscard]] bool Start(const Multiplayer::Coop::RenderedCoopJoin& Join) noexcept;
	[[nodiscard]] bool Tick() noexcept;
	[[nodiscard]] std::optional<f32> HealthFor(Multiplayer::EntityRef Body) const noexcept;
	[[nodiscard]] std::optional<Multiplayer::Coop::SurvivorConditions> ConditionsFor(Multiplayer::EntityRef Body) const noexcept;
	[[nodiscard]] std::optional<Multiplayer::Coop::SurvivorEquipment> EquipmentFor(Multiplayer::EntityRef Body) const noexcept;
	[[nodiscard]] const Multiplayer::Coop::OwnerInventoryRevision* InventoryFor(Multiplayer::EntityRef Body) const noexcept;
	[[nodiscard]] bool IsLoading() const noexcept { return Loading != LoadState::Idle; }
	void DetachLevel(CLevel&) noexcept;
	void NoteRendered() noexcept;

private:
	void QueueLoading();
	bool PollLoading();
	void FinishLoading();
	void Close() noexcept;
	bool OpenMap(const Multiplayer::Coop::LanMapAssignment&) noexcept override;
	void CloseMap() noexcept override;
	bool ApplyRoster(xr_span<const Multiplayer::Wire::CombatantSnapshot>, bool Initial) noexcept override;
	bool Spawn(const Multiplayer::Wire::HumanCombatantSnapshot&) noexcept override;
	bool Retire(Multiplayer::EntityRef) noexcept override;
	bool ApplyPose(const Multiplayer::Wire::SnapshotBatchHeader&, const Multiplayer::Wire::HumanCombatantSnapshot&) noexcept override;
	bool EnableControls(Multiplayer::Coop::ActorAssignment, Multiplayer::JoinBarrier, const Multiplayer::ClientCatchUp&) noexcept override;
	void PresentViewCues(Multiplayer::EntityRef, const Multiplayer::Coop::ViewCues&) noexcept override;
	Multiplayer::ReliableSendAttempt SendControl(xr_span<const u8>) noexcept override;
	Multiplayer::ReliableSendAttempt SendCommand(xr_span<const u8>) noexcept override;

	struct PresentedBody
	{
		Multiplayer::EntityRef Ref;
		xr_array<f32, 3> TracePosition{};
	};

	CLevel* Level;
	Multiplayer::Coop::CoopClientTransport Transport;
	Multiplayer::Coop::RenderedCoopSession Session;
	xr_array<PresentedBody, Multiplayer::MaxCombatants> Presented{};
	Multiplayer::EntityRef OwnBody;
	Multiplayer::JoinIdentity Identity;
	u64 Profile = 0;
	u64 LastInputAt = 0;
	bool MountedBefore = false;
	enum class LoadState { Idle, Queued, Started };
	LoadState Loading = LoadState::Idle;
	bool Rendered = false;
	bool Probe = false;
};
