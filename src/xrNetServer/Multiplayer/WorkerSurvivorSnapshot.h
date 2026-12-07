#pragma once

#include "InventoryPlace.h"
#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Multiplayer
{
inline constexpr u16 SurvivorSnapshotVersion = 3;
inline constexpr u16 SurvivorSnapshotMaxItems = 512;
inline constexpr u8 SurvivorSnapshotMaxSlot = 63;

using SurvivorItemPlace = InventoryPlace;

struct SurvivorAmmoBox
{
	u16 Rounds{};
	bool operator==(const SurvivorAmmoBox&) const = default;
};

struct SurvivorConsumable
{
	u8 Uses{};
	bool operator==(const SurvivorConsumable&) const = default;
};

struct SurvivorWeapon
{
	u16 Magazine{};
	u16 Chamber{};
	u8 AmmoTypes{};
	u8 ChamberType{};
	u8 Addons{};
	u8 Scope{};
	u8 FireMode{};
	bool Misfire{};
	bool operator==(const SurvivorWeapon&) const = default;
};

using SurvivorItemState = std::variant<std::monostate, SurvivorAmmoBox, SurvivorConsumable, SurvivorWeapon>;
struct SurvivorItem
{
	std::string Section;
	float Condition = 1.f;
	SurvivorItemPlace Place = SurvivorItemPlace::Ruck;
	u8 Slot = 0;
	SurvivorItemState State;
	bool operator==(const SurvivorItem&) const = default;
};

struct SurvivorPose
{
	float X{};
	float Y{};
	float Z{};
	float Yaw{};
	float Pitch{};
	float Roll{};
	bool operator==(const SurvivorPose&) const = default;
};

struct SurvivorSnapshot
{
	float Health = 1.f;
	u32 Money = 0;
	u8 ActiveSlot = 0;
	std::optional<SurvivorPose> Pose;
	std::vector<SurvivorItem> Items;
	float Satiety = 1.f;
	bool operator==(const SurvivorSnapshot&) const = default;
};

using SurvivorSnapshotBytes = std::vector<u8>;
// CSSN v3 adds satiety. Earlier records keep the full-satiety spawn default.
// V2 adds an optional map-local pose. V1 decodes with no saved pose.
[[nodiscard]] std::optional<SurvivorSnapshotBytes> EncodeSurvivorSnapshot(const SurvivorSnapshot& Snapshot);
[[nodiscard]] std::optional<SurvivorSnapshot> DecodeSurvivorSnapshot(xr_span<const u8> Bytes);
}
