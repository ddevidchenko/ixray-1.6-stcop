#pragma once

#include "../../xrNetServer/Multiplayer/ClientCatchUp.h"
#include "../../xrNetServer/Multiplayer/CoopMapTransfer.h"
#include "../../xrNetServer/Multiplayer/PlayerInput.h"

namespace Multiplayer::Coop
{
struct ActorAssignment
{
	JoinIdentity Peer;
	MapLease Lease;
	EntityRef Body;

	[[nodiscard]] bool IsBound() const noexcept
	{
		return Peer.IsBound() && Peer.WorldEpoch && Lease.Worker.Incarnation && Lease.Generation && Body.IsAssigned();
	}
	bool operator==(const ActorAssignment&) const = default;
};

struct ActorIntent
{
	s8 Forward = 0;
	s8 Right = 0;
	u16 HeldButtons = 0;
};

struct CapturedActorInput
{
	ActorAssignment Assignment;
	UserCommand Command;
};

// Serialized on the client owner lane. The session supplies the current catch-up state.
class ActorControls
{
public:
	[[nodiscard]] bool Select(ActorAssignment Assignment, u32 BaselineId) noexcept;
	[[nodiscard]] bool CanBind(ActorAssignment Assignment, JoinBarrier Barrier, const ClientCatchUp& CatchUp) const noexcept;
	[[nodiscard]] bool Bind(ActorAssignment Assignment, JoinBarrier Barrier, const ClientCatchUp& CatchUp) noexcept;
	[[nodiscard]] std::optional<ActorAssignment> Selected() const noexcept { return Target; }
	[[nodiscard]] bool IsBound() const noexcept { return AppliedBarrier.has_value(); }
	[[nodiscard]] bool IsReady(const ClientCatchUp& CatchUp) const noexcept;
	void RetireBody(EntityRef Body) noexcept;
	void Clear() noexcept;
	[[nodiscard]] std::optional<CapturedActorInput> Capture(const ClientCatchUp& CatchUp, u32 Tick, ActorIntent Intent,
		f32 Yaw, f32 Pitch) noexcept;

private:
	std::optional<ActorAssignment> Target;
	std::optional<JoinBarrier> AppliedBarrier;
	u32 SelectedBaseline = 0;
	u32 NextSequence = 0;
	bool TargetRetired = false;
};
}
