#pragma once

#include "BoundMessage.h"
#include "InventoryPlace.h"
#include "SurvivorEquipment.h"

#include <vector>

namespace Multiplayer::Coop
{
inline constexpr u16 MaxOwnerInventoryItems = 512;
inline constexpr std::size_t OwnerInventoryItemBytes = 17 + EquipmentSection::Capacity;

struct OwnerInventoryItem
{
	u16 ObjectId = InvalidObjectId;
	u64 Birth = 0;
	EquipmentSection Section;
	f32 Condition = 1.f;
	InventoryPlace Place = InventoryPlace::Ruck;
	u8 Slot = 0;
	bool Upgraded = false;

	bool operator==(const OwnerInventoryItem&) const = default;
};

using OwnerInventoryItems = std::vector<OwnerInventoryItem>;

[[nodiscard]] bool EncodeOwnerInventoryItems(xr_span<const OwnerInventoryItem>, EntityRef, xr_span<u8>) noexcept;
[[nodiscard]] bool DecodeOwnerInventoryItems(xr_span<const u8>, EntityRef, xr_span<OwnerInventoryItem>) noexcept;

struct OwnerInventoryRevision
{
	u32 Revision;
	OwnerInventoryItems Items;
};
}

namespace Multiplayer::Wire
{
inline constexpr std::size_t OwnerInventoryPageHeaderBytes = sizeof(u16) + 3 * sizeof(u32) + 2 * sizeof(u16);
inline constexpr u16 OwnerInventoryPageCapacity = (MaxPayloadSize - OwnerInventoryPageHeaderBytes) / Coop::OwnerInventoryItemBytes;

struct OwnerInventoryPage
{
	JoinIdentity Identity;
	u32 MessageSequence;
	EntityRef Body;
	u32 Revision;
	u16 Total;
	u16 Offset;
	xr_array<Coop::OwnerInventoryItem, OwnerInventoryPageCapacity> Records{};
};

[[nodiscard]] std::expected<std::size_t, BoundMessageError> EncodeOwnerInventoryPage(const OwnerInventoryPage&, xr_span<u8>) noexcept;
[[nodiscard]] std::expected<OwnerInventoryPage, BoundMessageError> DecodeOwnerInventoryPage(xr_span<const u8>) noexcept;
}

namespace Multiplayer::Coop
{
class OwnerInventoryReceiver
{
public:
	// On the owning session lane, after validating identity, readiness, and body.
	void Receive(const Wire::OwnerInventoryPage&) noexcept;
	void Reset() noexcept;
	[[nodiscard]] const OwnerInventoryRevision* Current() const noexcept { return Published ? &*Published : nullptr; }

private:
	std::optional<OwnerInventoryRevision> Pending;
	std::optional<OwnerInventoryRevision> Published;
	u16 PendingTotal = 0;
};
}
