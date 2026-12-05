#include "../../../xrGame/Multiplayer/WorkerSurvivorSnapshot.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>

namespace WorkerSurvivorSnapshotTests
{
namespace
{
using namespace Multiplayer;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

SurvivorSnapshot Fixture()
{
	return {.Health = .625f, .Money = 19023, .ActiveSlot = 3, .Items = {
		{.Section = "bandage"},
		{.Section = "ammo_9x18_fmj", .Condition = .75f, .State = SurvivorAmmoBox{17}},
		{.Section = "ammo_9x18_fmj", .State = SurvivorAmmoBox{47}},
		{.Section = "medkit", .State = SurvivorConsumable{2}},
		{.Section = "af_medusa", .Condition = .875f, .Place = SurvivorItemPlace::Belt},
		{.Section = "wpn_ak74", .Condition = .625f, .Place = SurvivorItemPlace::Slot, .Slot = 3,
			.State = SurvivorWeapon{.Magazine = 21, .Chamber = 1, .AmmoTypes = 0x12, .ChamberType = 2,
				.Addons = 1, .Scope = 2, .FireMode = 1, .Misfire = true}}
	}};
}

bool CheckRoundTrip()
{
	const auto Snapshot = Fixture();
	const auto Bytes = EncodeSurvivorSnapshot(Snapshot);
	bool Passed = Expect("v1 retains exact health, money, ordered quantities, equipment placement and active slot",
		Bytes && DecodeSurvivorSnapshot(*Bytes) == Snapshot);
	const SurvivorSnapshot Empty{.Health = 1.f, .Money = 0xffffffffu};
	const auto EmptyBytes = EncodeSurvivorSnapshot(Empty);
	Passed &= Expect("an empty inventory and the full money range round-trip",
		EmptyBytes && DecodeSurvivorSnapshot(*EmptyBytes) == Empty);
	if (!Bytes)
	{
		return false;
	}
	constexpr std::array<u8, 17> Header{'C', 'S', 'S', 'N', 1, 0, 6, 0,
		0, 0, 0x20, 0x3f, 0x4f, 0x4a, 0, 0, 3};
	Passed &= Expect("v1 has a stable little-endian header",
		Bytes->size() >= Header.size() && std::ranges::equal(xr_span(*Bytes).first(Header.size()), Header));
	for (std::size_t Size = 0; Size < Bytes->size(); ++Size)
	{
		Passed &= Expect("no truncated actor or item record can be restored", !DecodeSurvivorSnapshot(xr_span(*Bytes).first(Size)));
	}
	auto Invalid = *Bytes;
	Invalid.push_back(0);
	Passed &= Expect("trailing bytes are rejected", !DecodeSurvivorSnapshot(Invalid));
	Invalid = *Bytes;
	Invalid[4] = 2;
	Passed &= Expect("unknown versions are rejected without interpreting their inventory", !DecodeSurvivorSnapshot(Invalid));
	Invalid = *Bytes;
	Invalid[0] = 0;
	Passed &= Expect("bad signatures are rejected", !DecodeSurvivorSnapshot(Invalid));
	Invalid = *Bytes;
	Invalid[10] = 0xc0;
	Invalid[11] = 0x7f;
	Passed &= Expect("non-finite health from encoded bytes is rejected", !DecodeSurvivorSnapshot(Invalid));
	Invalid = *Bytes;
	Invalid.back() = 0x80;
	Passed &= Expect("unknown firearm flags from encoded bytes are rejected", !DecodeSurvivorSnapshot(Invalid));
	Invalid = *Bytes;
	const auto FirstTag = Header.size() + 1 + Snapshot.Items.front().Section.size() + sizeof(u32) + 2;
	Invalid[FirstTag] = 0xff;
	Passed &= Expect("unknown inventory payload tags from encoded bytes are rejected", !DecodeSurvivorSnapshot(Invalid));
	return Passed;
}

bool CheckValidation()
{
	auto Snapshot = Fixture();
	Snapshot.Health = std::numeric_limits<float>::quiet_NaN();
	bool Passed = Expect("survivor health must be finite", !EncodeSurvivorSnapshot(Snapshot));
	Snapshot.Health = 0.f;
	Passed &= Expect("a corpse is not a living survivor snapshot", !EncodeSurvivorSnapshot(Snapshot));

	Snapshot = Fixture();
	Snapshot.Items.front().Condition = 1.5f;
	Passed &= Expect("item condition must be in range", !EncodeSurvivorSnapshot(Snapshot));
	Snapshot = Fixture();
	Snapshot.Items.front().Section = std::string("ammo\0trailing", 13);
	Passed &= Expect("embedded terminators cannot change the section selected on restore", !EncodeSurvivorSnapshot(Snapshot));

	Snapshot = Fixture();
	Snapshot.Items.push_back(Snapshot.Items.back());
	Passed &= Expect("two items cannot claim the same equipment slot", !EncodeSurvivorSnapshot(Snapshot));
	Snapshot = Fixture();
	Snapshot.ActiveSlot = SurvivorSnapshotMaxSlot;
	Passed &= Expect("an active slot must reference an equipped item", !EncodeSurvivorSnapshot(Snapshot));
	Snapshot = Fixture();
	Snapshot.Items.front().Slot = 1;
	Passed &= Expect("ruck items cannot carry an equipment slot", !EncodeSurvivorSnapshot(Snapshot));
	Snapshot = Fixture();
	Snapshot.Items.resize(SurvivorSnapshotMaxItems + 1, SurvivorItem{.Section = "bandage"});
	Passed &= Expect("persisted inventory is bounded", !EncodeSurvivorSnapshot(Snapshot));
	return Passed;
}
}

bool Run()
{
	const bool RoundTrip = CheckRoundTrip();
	if (!CheckValidation() || !RoundTrip)
	{
		return false;
	}
	std::puts("Worker survivor snapshot checks passed");
	return true;
}
}
