#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer
{
// Monster abilities that still read the local actor or camera, or move bodies outside the physics step. Map workers
// fence them until each moves to tick time with its presentation on clients.
enum class MonsterAbility : u8
{
	Telekinesis,
	Flame,
	PsyControl,
	Vampire,
	Invisibility,
	HiddenFlight,
	Phantoms,
	Stomp,
	Jump,
	// Stays last.
	Aura,
};

[[nodiscard]] constexpr const char* MonsterAbilityName(MonsterAbility Ability) noexcept
{
	switch (Ability)
	{
		case MonsterAbility::Telekinesis: return "telekinesis";
		case MonsterAbility::Flame: return "flame";
		case MonsterAbility::PsyControl: return "psy control";
		case MonsterAbility::Vampire: return "vampire";
		case MonsterAbility::Invisibility: return "invisibility";
		case MonsterAbility::HiddenFlight: return "hidden flight";
		case MonsterAbility::Phantoms: return "phantoms";
		case MonsterAbility::Stomp: return "stomp";
		case MonsterAbility::Jump: return "jump";
		case MonsterAbility::Aura: return "aura";
	}
	return "unknown";
}

struct MonsterAbilityDecision
{
	bool Allowed;
	bool Report;

	bool operator==(const MonsterAbilityDecision&) const = default;
};

// One monster life's fence. A worker-owned monster skips every fenced ability and reports the first skip of each.
class WorkerMonsterAbilityFence
{
public:
	[[nodiscard]] MonsterAbilityDecision Check(bool WorkerOwned, MonsterAbility Ability) noexcept
	{
		if (!WorkerOwned)
		{
			return {true, false};
		}

		const u16 Bit = u16(1u << static_cast<u8>(Ability));
		const bool Report = (Reported & Bit) == 0;
		Reported |= Bit;
		return {false, Report};
	}

	void Reset() noexcept { Reported = 0; }

private:
	static_assert(static_cast<u8>(MonsterAbility::Aura) < 16, "The fence keeps one bit per ability");
	u16 Reported = 0;
};
}
