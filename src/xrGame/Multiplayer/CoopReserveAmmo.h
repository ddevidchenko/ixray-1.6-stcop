#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <limits>

namespace Multiplayer::Coop
{
template <typename SectionName>
struct ReserveAmmoBox
{
	SectionName Section;
	u16 Rounds;
};

template <typename Sections, typename Items, typename ReadBox>
[[nodiscard]] u32 CountReserveRounds(const Sections& Compatible, const Items& Belt, const Items& Rucksack, ReadBox Describe) noexcept
{
	const auto Count = [&](const Items& InventoryItems) {
		u64 Rounds = 0;
		for (const auto& Item : InventoryItems)
		{
			if (const auto Box = Describe(Item); Box && std::ranges::find(Compatible, Box->Section) != std::ranges::end(Compatible))
			{
				Rounds += Box->Rounds;
			}
		}
		return Rounds;
	};
	return static_cast<u32>(std::min<u64>(Count(Belt) + Count(Rucksack), std::numeric_limits<u32>::max()));
}
}
