#include "CoopActorControls.h"

namespace Multiplayer::Coop
{
bool ActorControls::Select(ActorAssignment) noexcept
{
	return false;
}

bool ActorControls::CanBind(ActorAssignment, JoinBarrier, const ClientCatchUp&) const noexcept
{
	return false;
}

bool ActorControls::Bind(ActorAssignment, JoinBarrier, const ClientCatchUp&) noexcept
{
	return false;
}

void ActorControls::Clear() noexcept
{
}

std::optional<CapturedActorInput> ActorControls::Capture(const ClientCatchUp&, u32, ActorIntent, f32, f32) noexcept
{
	return {};
}
}
