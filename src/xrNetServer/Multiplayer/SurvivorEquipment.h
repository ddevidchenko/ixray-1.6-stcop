#pragma once

#include "CombatantIdentity.h"
#include "CoopConfigName.h"

namespace Multiplayer::Coop
{
inline constexpr char EquipmentSectionCharset[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
using EquipmentSection = ConfigName<EquipmentSectionCharset>;
inline constexpr u8 MaxEquipmentSlot = 63;

struct EquippedFirearmState
{
	u16 ObjectId = InvalidObjectId;
	u64 Birth = 0;
	EquipmentSection Section;
	u16 Magazine = 0;
	u16 Chamber = 0;
	u32 ReserveRounds = 0;

	[[nodiscard]] bool IsValid() const noexcept
	{
		return ObjectId != InvalidObjectId && Birth != 0 && !Section.View().empty();
	}

	[[nodiscard]] u32 LoadedRounds() const noexcept { return u32{Magazine} + Chamber; }
	bool operator==(const EquippedFirearmState&) const = default;
};

struct SurvivorEquipment
{
	u8 ActiveSlot = 0;
	std::optional<EquippedFirearmState> Firearm;

	[[nodiscard]] bool IsValid() const noexcept
	{
		return ActiveSlot <= MaxEquipmentSlot && (!Firearm || (ActiveSlot != 0 && Firearm->IsValid()));
	}

	[[nodiscard]] bool IsValidFor(EntityRef Body) const noexcept
	{
		return Body.IsAssigned() && IsValid() && (!Firearm || Firearm->ObjectId != Body.ObjectId);
	}

	bool operator==(const SurvivorEquipment&) const = default;
};
}
