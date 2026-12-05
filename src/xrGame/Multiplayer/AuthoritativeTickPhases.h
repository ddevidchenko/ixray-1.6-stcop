#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer
{
// The clock invokes publication separately after recording the completed tick.
enum class TickPhase { Boundary, Decisions, Prepare, Physics, PoseHistory, Weapons, ResolveAndCommit };
inline constexpr u32 PhysicsSubsteps = 3;

struct TickPhaseContext
{
	TickPhase Phase;
	u64 Tick;
	u32 PhysicsSubstep = 0; // 1 through 3 during Physics.

	bool operator==(const TickPhaseContext&) const = default;
};

namespace Detail
{
template <class Execute>
bool RunAuthoritativeTickPhases(u64 Tick, Execute ExecutePhase)
{
	const auto Run = [&](TickPhase Phase, u32 Substep = 0) { return ExecutePhase(TickPhaseContext{Phase, Tick, Substep}); };
	if (!Run(TickPhase::Boundary) || !Run(TickPhase::Decisions) || !Run(TickPhase::Prepare))
	{
		return false;
	}
	for (u32 Substep = 1; Substep <= PhysicsSubsteps; ++Substep)
	{
		if (!Run(TickPhase::Physics, Substep))
		{
			return false;
		}
	}
	return Run(TickPhase::PoseHistory) && Run(TickPhase::Weapons) && Run(TickPhase::ResolveAndCommit);
}
}
}

