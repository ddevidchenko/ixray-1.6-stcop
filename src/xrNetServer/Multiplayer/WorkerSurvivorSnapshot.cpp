#include "WorkerSurvivorSnapshot.h"
#include "WireEndian.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace Multiplayer
{
namespace
{
constexpr std::array<u8, 4> Signature{'C', 'S', 'S', 'N'};
constexpr u8 MaxSectionLength = 63;
constexpr u16 LegacyVersion = 1;
constexpr u16 PoseVersion = 2;
constexpr std::size_t LegacyHeaderSize = 17;
constexpr std::size_t HeaderSize = LegacyHeaderSize + sizeof(u8) + sizeof(float);
constexpr std::size_t PoseSize = 6 * sizeof(u32);
constexpr std::size_t MaxItemSize = 1 + MaxSectionLength + 4 + 3 + 10;

enum class ItemTag : u8 { Plain, AmmoBox, Consumable, Weapon };

class SnapshotReader
{
public:
	explicit SnapshotReader(xr_span<const u8> Bytes) : Remaining(Bytes) {}

	template <std::unsigned_integral Value>
	bool Read(Value& Number)
	{
		if (Remaining.size() < sizeof(Value))
		{
			return false;
		}
		Number = Wire::Detail::ReadLittleEndian<Value>(Remaining.first<sizeof(Value)>());
		Remaining = Remaining.subspan(sizeof(Value));
		return true;
	}

	bool ReadSection(std::string& Section)
	{
		u8 Length;
		if (!Read(Length) || Length == 0 || Length > MaxSectionLength || Remaining.size() < Length)
		{
			return false;
		}
		Section.assign(reinterpret_cast<const char*>(Remaining.data()), Length);
		Remaining = Remaining.subspan(Length);
		return true;
	}

	bool Read(float& Number)
	{
		u32 Bits;
		if (!Read(Bits))
		{
			return false;
		}
		Number = std::bit_cast<float>(Bits);
		return true;
	}

	bool Empty() const { return Remaining.empty(); }

private:
	xr_span<const u8> Remaining;
};

template <std::unsigned_integral Value>
void Write(SurvivorSnapshotBytes& Bytes, Value Number)
{
	const auto Offset = Bytes.size();
	Bytes.resize(Offset + sizeof(Value));
	Wire::Detail::WriteLittleEndian<Value>(xr_span(Bytes).last<sizeof(Value)>(), Number);
}

void Write(SurvivorSnapshotBytes& Bytes, float Number)
{
	Write(Bytes, std::bit_cast<u32>(Number));
}

bool ValidSnapshot(const SurvivorSnapshot& Snapshot)
{
	if (!std::isfinite(Snapshot.Health) || Snapshot.Health <= 0.f ||
		!(Snapshot.Satiety >= 0.f && Snapshot.Satiety <= 1.f) ||
		Snapshot.Items.size() > SurvivorSnapshotMaxItems || Snapshot.ActiveSlot > SurvivorSnapshotMaxSlot)
	{
		return false;
	}
	if (const auto& Pose = Snapshot.Pose; Pose &&
		(!std::isfinite(Pose->X) || !std::isfinite(Pose->Y) || !std::isfinite(Pose->Z) ||
			!std::isfinite(Pose->Yaw) || !std::isfinite(Pose->Pitch) || !std::isfinite(Pose->Roll)))
	{
		return false;
	}

	std::array<bool, SurvivorSnapshotMaxSlot + 1> Slots{};
	for (const auto& Item : Snapshot.Items)
	{
		if (Item.Section.empty() || Item.Section.size() > MaxSectionLength ||
			!std::ranges::all_of(Item.Section, [](u8 Character) { return Character >= 33 && Character <= 126; }) ||
			!std::isfinite(Item.Condition) || Item.Condition < 0.f || Item.Condition > 1.f)
		{
			return false;
		}
		switch (Item.Place)
		{
		case SurvivorItemPlace::Slot:
			if (Item.Slot == 0 || Item.Slot > SurvivorSnapshotMaxSlot || Slots[Item.Slot])
			{
				return false;
			}
			Slots[Item.Slot] = true;
			break;
		case SurvivorItemPlace::Belt:
		case SurvivorItemPlace::Ruck:
			if (Item.Slot != 0)
			{
				return false;
			}
			break;
		default:
			return false;
		}
	}
	return Snapshot.ActiveSlot == 0 || Slots[Snapshot.ActiveSlot];
}

void WriteItemState(SurvivorSnapshotBytes& Bytes, const SurvivorItemState& State)
{
	if (const auto* Ammo = std::get_if<SurvivorAmmoBox>(&State))
	{
		Write(Bytes, static_cast<u8>(ItemTag::AmmoBox));
		Write(Bytes, Ammo->Rounds);
	}
	else if (const auto* Consumable = std::get_if<SurvivorConsumable>(&State))
	{
		Write(Bytes, static_cast<u8>(ItemTag::Consumable));
		Write(Bytes, Consumable->Uses);
	}
	else if (const auto* Weapon = std::get_if<SurvivorWeapon>(&State))
	{
		Write(Bytes, static_cast<u8>(ItemTag::Weapon));
		Write(Bytes, Weapon->Magazine);
		Write(Bytes, Weapon->Chamber);
		Write(Bytes, Weapon->AmmoTypes);
		Write(Bytes, Weapon->ChamberType);
		Write(Bytes, Weapon->Addons);
		Write(Bytes, Weapon->Scope);
		Write(Bytes, Weapon->FireMode);
		Write(Bytes, static_cast<u8>(Weapon->Misfire));
	}
	else
	{
		Write(Bytes, static_cast<u8>(ItemTag::Plain));
	}
}

bool ReadItemState(SnapshotReader& Reader, SurvivorItemState& State)
{
	u8 Tag;
	if (!Reader.Read(Tag))
	{
		return false;
	}
	switch (static_cast<ItemTag>(Tag))
	{
	case ItemTag::Plain:
		return true;
	case ItemTag::AmmoBox:
		return Reader.Read(State.emplace<SurvivorAmmoBox>().Rounds);
	case ItemTag::Consumable:
		return Reader.Read(State.emplace<SurvivorConsumable>().Uses);
	case ItemTag::Weapon:
	{
		auto& Weapon = State.emplace<SurvivorWeapon>();
		u8 Flags;
		if (!Reader.Read(Weapon.Magazine) || !Reader.Read(Weapon.Chamber) ||
			!Reader.Read(Weapon.AmmoTypes) || !Reader.Read(Weapon.ChamberType) || !Reader.Read(Weapon.Addons) ||
			!Reader.Read(Weapon.Scope) || !Reader.Read(Weapon.FireMode) || !Reader.Read(Flags) || Flags > 1)
		{
			return false;
		}
		Weapon.Misfire = Flags != 0;
		return true;
	}
	default:
		return false;
	}
}
}

std::optional<SurvivorSnapshotBytes> EncodeSurvivorSnapshot(const SurvivorSnapshot& Snapshot)
{
	if (!ValidSnapshot(Snapshot))
	{
		return std::nullopt;
	}

	SurvivorSnapshotBytes Bytes;
	Bytes.reserve(HeaderSize + (Snapshot.Pose ? PoseSize : 0) + Snapshot.Items.size() * MaxItemSize);
	Bytes.insert(Bytes.end(), Signature.begin(), Signature.end());
	Write(Bytes, SurvivorSnapshotVersion);
	Write(Bytes, static_cast<u16>(Snapshot.Items.size()));
	Write(Bytes, Snapshot.Health);
	Write(Bytes, Snapshot.Money);
	Write(Bytes, Snapshot.ActiveSlot);
	Write(Bytes, static_cast<u8>(Snapshot.Pose.has_value()));
	if (const auto& Pose = Snapshot.Pose)
	{
		Write(Bytes, Pose->X);
		Write(Bytes, Pose->Y);
		Write(Bytes, Pose->Z);
		Write(Bytes, Pose->Yaw);
		Write(Bytes, Pose->Pitch);
		Write(Bytes, Pose->Roll);
	}
	Write(Bytes, Snapshot.Satiety);
	for (const auto& Item : Snapshot.Items)
	{
		Write(Bytes, static_cast<u8>(Item.Section.size()));
		Bytes.insert(Bytes.end(), Item.Section.begin(), Item.Section.end());
		Write(Bytes, Item.Condition);
		Write(Bytes, static_cast<u8>(Item.Place));
		Write(Bytes, Item.Slot);
		WriteItemState(Bytes, Item.State);
	}
	return Bytes;
}

std::optional<SurvivorSnapshot> DecodeSurvivorSnapshot(xr_span<const u8> Bytes)
{
	if (Bytes.size() < LegacyHeaderSize || Bytes.size() > HeaderSize + PoseSize + SurvivorSnapshotMaxItems * MaxItemSize ||
		!std::ranges::equal(Bytes.first(Signature.size()), Signature))
	{
		return std::nullopt;
	}

	SnapshotReader Reader(Bytes.subspan(Signature.size()));
	SurvivorSnapshot Snapshot;
	u16 Version;
	u16 Count;
	if (!Reader.Read(Version) || (Version != LegacyVersion && Version != PoseVersion && Version != SurvivorSnapshotVersion) ||
		!Reader.Read(Count) || Count > SurvivorSnapshotMaxItems ||
		!Reader.Read(Snapshot.Health) || !Reader.Read(Snapshot.Money) || !Reader.Read(Snapshot.ActiveSlot))
	{
		return std::nullopt;
	}
	if (Version >= PoseVersion)
	{
		u8 Present;
		if (!Reader.Read(Present) || Present > 1)
		{
			return std::nullopt;
		}
		if (Present)
		{
			auto& Pose = Snapshot.Pose.emplace();
			if (!Reader.Read(Pose.X) || !Reader.Read(Pose.Y) || !Reader.Read(Pose.Z) ||
				!Reader.Read(Pose.Yaw) || !Reader.Read(Pose.Pitch) || !Reader.Read(Pose.Roll))
			{
				return std::nullopt;
			}
		}
	}
	if (Version == SurvivorSnapshotVersion && !Reader.Read(Snapshot.Satiety))
	{
		return std::nullopt;
	}
	Snapshot.Items.resize(Count);
	for (auto& Item : Snapshot.Items)
	{
		u8 Place;
		if (!Reader.ReadSection(Item.Section) || !Reader.Read(Item.Condition) || !Reader.Read(Place) ||
			!Reader.Read(Item.Slot) || !ReadItemState(Reader, Item.State))
		{
			return std::nullopt;
		}
		Item.Place = static_cast<SurvivorItemPlace>(Place);
	}
	if (!Reader.Empty() || !ValidSnapshot(Snapshot))
	{
		return std::nullopt;
	}
	return Snapshot;
}
}
