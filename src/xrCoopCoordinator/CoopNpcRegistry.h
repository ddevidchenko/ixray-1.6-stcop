#pragma once

#include "CoopWorkerMapGameplay.h"

#include <memory>

namespace Multiplayer::Coop
{
// One registry belongs to one map-worker incarnation. A capture replaces the
// complete committed NPC image. Peer visibility never changes this registry.
class CoopNpcRegistry
{
public:
	[[nodiscard]] bool Commit(xr_span<const Wire::StalkerCombatantSnapshot>,
		xr_span<const Wire::MutantCombatantSnapshot>, xr_span<const Wire::CombatantSnapshot> Survivors) noexcept;
	[[nodiscard]] const Wire::CombatantSnapshot* Find(EntityRef) const noexcept;
	[[nodiscard]] std::size_t SelectNearby(const xr_array<f32, 3>& Origin, xr_span<Wire::CombatantSnapshot> Output) const noexcept;

private:
	using SlotGenerations = xr_array<u32, InvalidObjectId>;

	[[nodiscard]] const Wire::CombatantSnapshot* FindSlot(u16) const noexcept;
	xr_array<Wire::CombatantSnapshot, Ipc::MaxWorkerNpcs> Records;
	std::size_t Count = 0;
	std::unique_ptr<SlotGenerations> Generations;
};
}
