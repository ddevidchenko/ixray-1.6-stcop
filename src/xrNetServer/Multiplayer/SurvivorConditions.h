#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer::Coop
{
struct SurvivorConditions
{
	f32 Stamina{};
	f32 Radiation{};
	f32 Satiety{};
	f32 Thirst{};

	[[nodiscard]] constexpr bool IsValid() const noexcept
	{
		const auto Normalized = [](f32 Value) { return Value >= 0.f && Value <= 1.f; };
		return Normalized(Stamina) && Normalized(Radiation) && Normalized(Satiety) && Normalized(Thirst);
	}

	bool operator==(const SurvivorConditions&) const = default;
};
}
