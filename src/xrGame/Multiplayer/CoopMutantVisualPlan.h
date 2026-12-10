#pragma once

#include "CoopStalkerMotion.h"

#include <numbers>

namespace Multiplayer::Coop
{
enum class CoopMutantMesh
{
	None,
	Body,
	Cloaked,
};

struct CoopMutantVisualPlan
{
	CoopMutantMesh Mesh = CoopMutantMesh::None;
	xr_array<f32, 3> Orientation{};
};

[[nodiscard]] constexpr CoopMutantVisualPlan PlanCoopMutantVisual(const Wire::MutantCombatantSnapshot& Snapshot) noexcept
{
	using enum Wire::SnapshotMutantVisibility;
	auto Mesh = CoopMutantMesh::None;
	switch (Snapshot.Visibility())
	{
	case Visible: Mesh = CoopMutantMesh::Body; break;
	case Cloaked: Mesh = CoopMutantMesh::Cloaked; break;
	case Hidden: break;
	}

	// The worker exports movement yaw and pitch, which have opposite signs to X-Ray's HPB angles.
	constexpr f32 Units = std::numbers::pi_v<f32> / 32768.f;
	return {Mesh, {-static_cast<s16>(Snapshot.State.BodyYaw) * Units, -Snapshot.BodyPitch * Units, Snapshot.BodyRoll * Units}};
}

template <class Lookup>
[[nodiscard]] auto SelectCoopMutantMotion(const Wire::MutantCombatantSnapshot& Snapshot, Lookup Find) noexcept
{
	return SelectCoopNpcMotion(Snapshot, Find);
}
}
