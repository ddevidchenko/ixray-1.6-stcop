#include "../../../xrGame/Multiplayer/WorkerMonsterAbilities.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

namespace WorkerMonsterAbilitiesTests
{
namespace
{
using namespace Multiplayer;
using enum MonsterAbility;

// Bloodsucker invisibility and the poltergeist's hidden flight stay fenced on workers. Every other ability runs on ticks.
constexpr MonsterAbility Fenced[]{Invisibility, HiddenFlight};
constexpr MonsterAbility Abilities[]{Telekinesis, GraviWave, WeaponSnatch, PoltergeistTelekinesis, LiftedWeapons, Flame, PsyControl, PsyTube, Vampire, Invisibility, HiddenFlight, Phantoms, Stomp, Jump, ControllerAura};
constexpr MonsterAbilityDecision Run{true, false};
constexpr MonsterAbilityDecision Skip{false, false};
constexpr MonsterAbilityDecision SkipAndReport{false, true};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckOrdinaryLevels()
{
	WorkerMonsterAbilityFence Fence;
	bool Correct = true;
	for (const auto Ability : Abilities)
	{
		Correct &= Fence.Check(false, Ability) == Run && Fence.Check(false, Ability) == Run;
	}
	return Expect("monsters that a map worker does not own use every ability without a report", Correct);
}

bool CheckWorkerFence()
{
	WorkerMonsterAbilityFence Fence;
	bool Correct = true;
	for (const auto Ability : Fenced)
	{
		Correct &= !RunsOnWorkers(Ability) && Fence.Check(true, Ability) == SkipAndReport;
	}
	// Abilities are retried on later ticks, and the log names each skipped ability once.
	for (const auto Ability : Fenced)
	{
		Correct &= Fence.Check(true, Ability) == Skip;
	}

	WorkerMonsterAbilityFence Interleaved;
	const bool Independent = Interleaved.Check(true, HiddenFlight) == SkipAndReport && Interleaved.Check(true, HiddenFlight) == Skip &&
		Interleaved.Check(true, Invisibility) == SkipAndReport && Interleaved.Check(true, HiddenFlight) == Skip &&
		Interleaved.Check(true, Invisibility) == Skip;
	return Expect("a worker-owned monster skips every fenced ability and reports each one once",
		Correct && Independent);
}

bool CheckTickAbilities()
{
	WorkerMonsterAbilityFence Fence;
	bool Correct = RunsOnWorkers(Telekinesis) && RunsOnWorkers(LiftedWeapons) && RunsOnWorkers(PoltergeistTelekinesis) && RunsOnWorkers(Flame) &&
				   RunsOnWorkers(GraviWave) && RunsOnWorkers(WeaponSnatch) && RunsOnWorkers(Stomp) &&
				   RunsOnWorkers(Jump) && RunsOnWorkers(Phantoms) && RunsOnWorkers(PsyControl) &&
				   RunsOnWorkers(PsyTube) && RunsOnWorkers(ControllerAura) && RunsOnWorkers(Vampire);
	Correct &= Fence.Check(true, Telekinesis) == Run && Fence.Check(true, Telekinesis) == Run;
	Correct &= Fence.Check(true, LiftedWeapons) == Run && Fence.Check(true, LiftedWeapons) == Run;
	Correct &= Fence.Check(true, PoltergeistTelekinesis) == Run && Fence.Check(true, PoltergeistTelekinesis) == Run;
	Correct &= Fence.Check(true, Flame) == Run && Fence.Check(true, Flame) == Run;
	Correct &= Fence.Check(true, GraviWave) == Run && Fence.Check(true, GraviWave) == Run;
	Correct &= Fence.Check(true, WeaponSnatch) == Run && Fence.Check(true, WeaponSnatch) == Run;
	Correct &= Fence.Check(true, Stomp) == Run && Fence.Check(true, Stomp) == Run;
	Correct &= Fence.Check(true, Jump) == Run && Fence.Check(true, Jump) == Run;
	Correct &= Fence.Check(true, Phantoms) == Run && Fence.Check(true, Phantoms) == Run;
	Correct &= Fence.Check(true, PsyControl) == Run && Fence.Check(true, PsyControl) == Run;
	Correct &= Fence.Check(true, PsyTube) == Run && Fence.Check(true, PsyTube) == Run;
	Correct &= Fence.Check(true, ControllerAura) == Run && Fence.Check(true, ControllerAura) == Run;
	Correct &= Fence.Check(true, Vampire) == Run && Fence.Check(true, Vampire) == Run;
	// The abilities that run on ticks do not unfence the poltergeist's hidden flight or the bloodsucker's invisibility.
	Correct &= Fence.Check(true, HiddenFlight) == SkipAndReport && Fence.Check(true, Invisibility) == SkipAndReport && Fence.Check(true, Flame) == Run;
	return Expect("object telekinesis of both monsters, lifted weapons, the poltergeist flame, the gravi wave, the weapon snatch, the stomp, jumps, psy dog phantoms, the controller's psy control, psy tube and aura and the bloodsucker's vampire run on a worker without a report, apart from the abilities still fenced", Correct);
}

bool CheckNewLife()
{
	WorkerMonsterAbilityFence Fence;
	bool Correct = Fence.Check(true, Invisibility) == SkipAndReport && Fence.Check(true, Invisibility) == Skip;
	Fence.Reset();
	Correct &= Fence.Check(true, Invisibility) == SkipAndReport && Fence.Check(true, HiddenFlight) == SkipAndReport;
	return Expect("a new life of the monster reports its skipped abilities again", Correct);
}

bool CheckNames()
{
	std::set<std::string> Names;
	bool Correct = true;
	for (const auto Ability : Abilities)
	{
		const char* Name = MonsterAbilityName(Ability);
		Correct &= Name && std::strlen(Name) > 0 && Names.insert(Name).second;
	}
	return Expect("every ability has its own name for the worker log", Correct);
}
}

bool Run()
{
	bool Passed = CheckOrdinaryLevels();
	Passed &= CheckWorkerFence();
	Passed &= CheckTickAbilities();
	Passed &= CheckNewLife();
	Passed &= CheckNames();
	if (Passed)
	{
		std::puts("Worker monster ability checks passed");
	}
	return Passed;
}
}
