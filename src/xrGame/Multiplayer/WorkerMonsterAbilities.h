#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer
{
// Monster abilities that map workers check before use. Abilities that still read the local actor or camera, or move
// bodies outside the physics step, stay fenced until each moves to tick time with its presentation on clients.
enum class MonsterAbility : u8
{
	// Burer object and grenade telekinesis, which runs on worker ticks.
	Telekinesis,
	// The burer's gravi wave, which travels on worker ticks.
	GraviWave,
	WeaponSnatch,
	PoltergeistTelekinesis,
	// Lifted weapons that fire at the enemy. Burer weapons fire on the worker firearm lane.
	LiftedWeapons,
	// Poltergeist flames, which burn on worker ticks.
	Flame,
	// The controller's enemy control and control hit. Its psy hit lands as a telepathic hit on worker ticks.
	PsyControl,
	// The controller's psy tube, which holds one survivor at a time, pushes it and strikes it on worker ticks.
	PsyTube,
	// The bloodsucker's vampire attack, which restrains one survivor at a time and bites it on worker ticks.
	Vampire,
	// The bloodsucker's cloak, which hides it on worker ticks while presenting levels swap its model.
	Invisibility,
	HiddenFlight,
	// Psy dog phantoms, which the worker spawns as monsters of its own.
	Phantoms,
	Stomp,
	Jump,
	// The controller's psy aura, which runs a hit cycle for each player inside it on worker ticks. Monster aura damage
	// runs from each player's condition. Stays last.
	ControllerAura,
};

[[nodiscard]] constexpr const char* MonsterAbilityName(MonsterAbility Ability) noexcept
{
	switch (Ability)
	{
		case MonsterAbility::Telekinesis: return "telekinesis";
		case MonsterAbility::GraviWave:
			return "gravi wave";
		case MonsterAbility::WeaponSnatch:
			return "weapon snatch";
		case MonsterAbility::PoltergeistTelekinesis:
			return "poltergeist telekinesis";
		case MonsterAbility::LiftedWeapons:
			return "lifted weapons";
		case MonsterAbility::Flame: return "flame";
		case MonsterAbility::PsyControl: return "psy control";
		case MonsterAbility::PsyTube: return "psy tube";
		case MonsterAbility::Vampire: return "vampire";
		case MonsterAbility::Invisibility: return "invisibility";
		case MonsterAbility::HiddenFlight: return "hidden flight";
		case MonsterAbility::Phantoms: return "phantoms";
		case MonsterAbility::Stomp: return "stomp";
		case MonsterAbility::Jump: return "jump";
		case MonsterAbility::ControllerAura: return "controller aura";
	}
	return "unknown";
}

[[nodiscard]] constexpr bool RunsOnWorkers(MonsterAbility Ability) noexcept
{
	return Ability == MonsterAbility::Telekinesis || Ability == MonsterAbility::PoltergeistTelekinesis || Ability == MonsterAbility::LiftedWeapons ||
		   Ability == MonsterAbility::Flame || Ability == MonsterAbility::GraviWave ||
		   Ability == MonsterAbility::WeaponSnatch || Ability == MonsterAbility::Stomp || Ability == MonsterAbility::Jump ||
		   Ability == MonsterAbility::Phantoms || Ability == MonsterAbility::PsyControl ||
		   Ability == MonsterAbility::PsyTube || Ability == MonsterAbility::ControllerAura || Ability == MonsterAbility::Vampire ||
		   Ability == MonsterAbility::Invisibility;
}

struct MonsterAbilityDecision
{
	bool Allowed;
	bool Report;

	bool operator==(const MonsterAbilityDecision&) const = default;
};

// One monster life's fence. A worker-owned monster skips every ability that does not run on workers and reports the
// first skip of each.
class WorkerMonsterAbilityFence
{
public:
	[[nodiscard]] MonsterAbilityDecision Check(bool WorkerOwned, MonsterAbility Ability) noexcept
	{
		if (!WorkerOwned || RunsOnWorkers(Ability))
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
	static_assert(static_cast<u8>(MonsterAbility::ControllerAura) < 16, "The fence keeps one bit per ability");
	u16 Reported = 0;
};
}
