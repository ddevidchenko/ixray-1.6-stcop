#pragma once

#include "../../xrNetServer/Multiplayer/CombatantSnapshot.h"

#include <memory>

namespace Multiplayer::Coop
{
class CoopNpcVisual;

// Owns visual-only objects for the currently mounted client map.
class CoopNpcPresentation
{
public:
	CoopNpcPresentation() noexcept;
	~CoopNpcPresentation();
	CoopNpcPresentation(const CoopNpcPresentation&) = delete;
	CoopNpcPresentation& operator=(const CoopNpcPresentation&) = delete;

	[[nodiscard]] static bool CanPresent(const Wire::CombatantSnapshot&) noexcept;
	[[nodiscard]] bool Spawn(const Wire::CombatantSnapshot&) noexcept;
	[[nodiscard]] bool Apply(const Wire::CombatantSnapshot&) noexcept;
	void ProbeDraw(const Wire::CombatantSnapshot&, u64 Owner, u32 Epoch, u32 Tick) noexcept;
	void Retire(EntityRef) noexcept;
	void Reset() noexcept;

private:
	struct DestroyVisual
	{
		void operator()(CoopNpcVisual*) const noexcept;
	};
	using View = std::unique_ptr<CoopNpcVisual, DestroyVisual>;
	[[nodiscard]] View* Find(EntityRef) noexcept;
	xr_array<View, MaxCombatants> Visuals{};
};
}
