#include "../../../xrGame/Multiplayer/WorkerSurvivorSnapshot.h"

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
			.State = SurvivorWeapon{.Magazine = 21, .Chamber = 1, .Misfire = true}}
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
	Passed &= Expect("encoding writes a distinct signature and a little-endian v1 header",
		Bytes->size() >= 6 && (*Bytes)[0] == 'C' && (*Bytes)[1] == 'S' && (*Bytes)[2] == 'S' &&
		(*Bytes)[3] == 'N' && (*Bytes)[4] == 1 && (*Bytes)[5] == 0);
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
	Invalid[0] = 0;
	Passed &= Expect("bad signatures are rejected", !DecodeSurvivorSnapshot(Invalid));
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
