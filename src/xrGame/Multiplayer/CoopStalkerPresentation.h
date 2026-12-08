#pragma once

#include "../../xrNetServer/Multiplayer/CombatantSnapshot.h"

#include <memory>

namespace Multiplayer::Coop
{
class CoopStalkerVisual;

// Owns visual-only objects for the currently mounted client map.
class CoopStalkerPresentation
{
public:
	CoopStalkerPresentation() noexcept;
	~CoopStalkerPresentation();
	CoopStalkerPresentation(const CoopStalkerPresentation&) = delete;
	CoopStalkerPresentation& operator=(const CoopStalkerPresentation&) = delete;

	[[nodiscard]] bool Spawn(const Wire::StalkerCombatantSnapshot&) noexcept;
	void Apply(const Wire::StalkerCombatantSnapshot&) noexcept;
	void ProbeDraw(const Wire::StalkerCombatantSnapshot&, u64 Owner, u32 Epoch, u32 Tick) noexcept;
	void Retire(EntityRef) noexcept;
	void Reset() noexcept;

private:
	struct DestroyVisual
	{
		void operator()(CoopStalkerVisual*) const noexcept;
	};
	using View = std::unique_ptr<CoopStalkerVisual, DestroyVisual>;
	[[nodiscard]] View* Find(EntityRef) noexcept;
	xr_array<View, MaxCombatants> Visuals{};
};
}
