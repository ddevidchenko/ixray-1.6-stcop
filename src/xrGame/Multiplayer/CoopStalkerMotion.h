#pragma once

#include "../../xrNetServer/Multiplayer/CombatantSnapshot.h"

namespace Multiplayer::Coop
{
enum class StalkerMotionChannel
{
	Action,
	Locomotion,
	CrouchIdle,
	Idle,
	Death,
};

[[nodiscard]] constexpr f32 CoopStalkerPhaseFraction(u16 Phase) noexcept
{
	return static_cast<f32>(Phase) / 65535.f;
}

// Look up authored motion names on the local model. The lookup is called only
// with semantic keys. Animation table indexes never cross the network.
template <class Snapshot, class Lookup>
[[nodiscard]] auto SelectCoopNpcMotion(const Snapshot& Pose, Lookup Find) noexcept
{
	struct Sample
	{
		decltype(Find(StalkerMotionChannel::Idle, u16{})) Motion;
		u16 Phase;
	};
	if (Pose.IsDead())
	{
		return Sample{Find(StalkerMotionChannel::Death, 0), u16(-1)};
	}
	if (Pose.Action.SemanticId)
	{
		if (const auto Action = Find(StalkerMotionChannel::Action, Pose.Action.SemanticId))
		{
			return Sample{Action, Pose.Action.Phase};
		}
	}
	if (Pose.Locomotion.SemanticId)
	{
		if (const auto Locomotion = Find(StalkerMotionChannel::Locomotion, Pose.Locomotion.SemanticId))
		{
			return Sample{Locomotion, Pose.Locomotion.Phase};
		}
	}
	if (Pose.State.Stance == Wire::SnapshotStance::Crouched)
	{
		if (const auto Crouch = Find(StalkerMotionChannel::CrouchIdle, 0))
		{
			return Sample{Crouch, 0};
		}
	}
	return Sample{Find(StalkerMotionChannel::Idle, 0), 0};
}

template <class Lookup>
[[nodiscard]] auto SelectCoopStalkerMotion(const Wire::StalkerCombatantSnapshot& Snapshot, Lookup Find) noexcept
{
	return SelectCoopNpcMotion(Snapshot, Find);
}
}
