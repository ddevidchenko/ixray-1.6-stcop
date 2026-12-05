#pragma once

#include "Multiplayer/CoopRenderedSession.h"
#include "../xrNetServer/CoopClientTransport.h"

class CLevel;

class CoopLevelSession final : private Multiplayer::Coop::ICoopRenderedWorld, private Multiplayer::Coop::ICoopClientPackets
{
public:
	explicit CoopLevelSession(CLevel& Level) noexcept;
	~CoopLevelSession();
	[[nodiscard]] bool Start(const Multiplayer::Coop::RenderedCoopJoin& Join) noexcept;
	[[nodiscard]] bool Tick() noexcept;
	[[nodiscard]] bool HasMap() const noexcept { return Session.HasMap(); }
	void NoteRendered() noexcept;
	void Close() noexcept;

private:
	bool OpenMap(const Multiplayer::Coop::LanMapAssignment&) noexcept override;
	void CloseMap() noexcept override;
	bool ApplyRoster(xr_span<const Multiplayer::Wire::CombatantSnapshot>, bool Initial) noexcept override;
	bool Spawn(const Multiplayer::Wire::HumanCombatantSnapshot&) noexcept override;
	bool Retire(Multiplayer::EntityRef) noexcept override;
	bool ApplyPose(const Multiplayer::Wire::SnapshotBatchHeader&, const Multiplayer::Wire::HumanCombatantSnapshot&) noexcept override;
	bool EnableControls(Multiplayer::Coop::ActorAssignment, Multiplayer::JoinBarrier, const Multiplayer::ClientCatchUp&) noexcept override;
	Multiplayer::ReliableSendAttempt SendControl(xr_span<const u8>) noexcept override;
	Multiplayer::ReliableSendAttempt SendCommand(xr_span<const u8>) noexcept override;

	struct PresentedBody
	{
		Multiplayer::EntityRef Ref;
		xr_array<f32, 3> TracePosition{};
	};

	CLevel& Level;
	Multiplayer::Coop::CoopClientTransport Transport;
	Multiplayer::Coop::RenderedCoopSession Session;
	xr_array<PresentedBody, Multiplayer::MaxCombatants> Presented{};
	Multiplayer::EntityRef OwnBody;
	Multiplayer::JoinIdentity Identity;
	Multiplayer::Coop::MapLease Lease;
	u64 Profile = 0;
	u64 LastInputAt = 0;
	bool Rendered = false;
	bool Probe = false;
};
