#include "../../../xrGame/Multiplayer/CoopReserveAmmo.h"
#include "../../../xrCore/_stl_extensions_nonalloc.h"

#include <cstdio>
#include <limits>
#include <optional>

namespace CoopReserveAmmoTests
{
namespace
{
using namespace Multiplayer::Coop;
using Box = ReserveAmmoBox<xr_string_view>;

constexpr auto ReadBox = [](const std::optional<Box>& Item) { return Item; };

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}
}

bool Run()
{
	constexpr xr_string_view Standard = "ammo_9x18_fmj";
	constexpr xr_string_view Alternate = "ammo_9x18_pmm";
	constexpr xr_array Compatible{Standard, Alternate, Standard};
	constexpr xr_array<std::optional<Box>, 4> Belt{Box{Standard, 10}, Box{"ammo_9x19_fmj", 47}, std::nullopt, Box{Alternate, 0}};
	constexpr xr_array<std::optional<Box>, 4> Rucksack{Box{Alternate, 21}, Box{Standard, 7}, std::nullopt, Box{"ammo_vog-25", 4}};
	bool Passed = Expect("reserve sums each compatible box once across belt and rucksack",
		CountReserveRounds(Compatible, Belt, Rucksack, ReadBox) == 38);

	constexpr xr_array<std::optional<Box>, 4> Empty{};
	Passed &= Expect("empty containers or an empty compatibility list have no reserve",
		CountReserveRounds(Compatible, Empty, Empty, ReadBox) == 0 &&
		CountReserveRounds(xr_array<xr_string_view, 0>{}, Belt, Rucksack, ReadBox) == 0);

	constexpr Box FullBox{Standard, std::numeric_limits<u16>::max()};
	constexpr xr_array<std::optional<Box>, 4> Full{FullBox, FullBox};
	Passed &= Expect("several boxes can hold more rounds than a single 16-bit box",
		CountReserveRounds(Compatible, Full, Empty, ReadBox) == 131'070);

	auto Changed = Rucksack;
	Changed[0]->Rounds -= 5;
	Changed[1].reset();
	Passed &= Expect("the next count observes rounds consumed or removed from the inventory",
		CountReserveRounds(Compatible, Belt, Changed, ReadBox) == 26);
	return Passed;
}
}
