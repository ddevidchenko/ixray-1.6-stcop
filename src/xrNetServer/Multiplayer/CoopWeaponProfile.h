#pragma once

#include "SurvivorEquipment.h"

namespace Multiplayer::Coop
{
// The content profile ID is FNV-1a over the canonical config section. Zero denotes no weapon.
[[nodiscard]] inline u32 CoopWeaponProfileId(const EquipmentSection& Section) noexcept
{
	const auto Name = Section.View();
	if (Name.empty())
	{
		return 0;
	}
	u32 Hash = 2166136261u;
	for (const char Character : Name)
	{
		Hash = (Hash ^ static_cast<u8>(Character)) * 16777619u;
	}
	return Hash;
}

template <class Sections, class ReadSection>
[[nodiscard]] std::optional<EquipmentSection> FindCoopWeaponSection(u32 Profile, const Sections& Candidates, ReadSection Read) noexcept
{
	if (!Profile)
	{
		return {};
	}
	std::optional<EquipmentSection> Found;
	for (const auto& Entry : Candidates)
	{
		const auto Section = Read(Entry);
		if (!Section || CoopWeaponProfileId(*Section) != Profile)
		{
			continue;
		}
		if (Found && *Found != *Section)
		{
			return {};
		}
		Found = Section;
	}
	return Found;
}
}
