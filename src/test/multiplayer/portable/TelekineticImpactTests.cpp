#include "../../../xrGame/Multiplayer/TelekineticImpact.h"

#include <cstdio>
#include <vector>

namespace TelekineticImpactTests
{
namespace
{
using namespace Multiplayer;
using enum TelekineticTarget;

constexpr TelekineticHitFactors Factors{0.1f, 0.2f, 0.3f, 0.4f};
// The authored difficulties: novice, stalker, veteran and master.
constexpr u32 Veteran = 2;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

TelekineticContact Contact(TelekineticTarget Target)
{
	TelekineticContact Result;
	Result.Target = Target;
	Result.Difficulty = Veteran;
	return Result;
}

bool CheckStruckTarget()
{
	// A stalker takes the stalker factor at every difficulty and leaves every player's stamina alone.
	bool Correct = ResolveTelekineticImpact(Factors, Contact(Stalker)) == TelekineticImpact{0.2f, false, false};

	auto Local = Contact(Actor);
	Local.LocalActor = true;
	Correct &= ResolveTelekineticImpact(Factors, Local) == TelekineticImpact{0.3f, true, true};

	// Another player on an ordinary level takes the hit and loses stamina, but the local HUD does not react.
	Correct &= ResolveTelekineticImpact(Factors, Contact(Actor)) == TelekineticImpact{0.3f, true, false};

	// A map worker has no local player, even when a survivor is registered as the level's actor.
	auto Survivor = Contact(Actor);
	Survivor.Worker = true;
	Survivor.LocalActor = true;
	Correct &= ResolveTelekineticImpact(Factors, Survivor) == TelekineticImpact{0.3f, true, false};
	return Expect("a thrown object hits the struck target, and only the local player on an ordinary level reacts locally", Correct);
}

bool CheckGodMode()
{
	auto Local = Contact(Actor);
	Local.LocalActor = true;
	Local.GodMode = true;
	bool Correct = !ResolveTelekineticImpact(Factors, Local).Hits();

	// God mode is a local console setting, so it protects neither other players nor stalkers.
	auto Remote = Contact(Actor);
	Remote.GodMode = true;
	Correct &= ResolveTelekineticImpact(Factors, Remote) == TelekineticImpact{0.3f, true, false};
	auto Survivor = Remote;
	Survivor.Worker = true;
	Survivor.LocalActor = true;
	Correct &= ResolveTelekineticImpact(Factors, Survivor) == TelekineticImpact{0.3f, true, false};
	auto Bystander = Contact(Stalker);
	Bystander.GodMode = true;
	Correct &= ResolveTelekineticImpact(Factors, Bystander) == TelekineticImpact{0.2f, false, false};
	return Expect("god mode protects only the local player", Correct);
}

bool CheckNoImpact()
{
	bool Correct = ResolveTelekineticImpact(Factors, Contact(Other)) == TelekineticImpact{};
	for (const auto Target : {Actor, Stalker})
	{
		auto Dead = Contact(Target);
		Dead.Alive = false;
		auto Invulnerable = Contact(Target);
		Invulnerable.Invulnerable = true;
		auto Filtered = Contact(Target);
		Filtered.Collides = false;
		Correct &= ResolveTelekineticImpact(Factors, Dead) == TelekineticImpact{} &&
				   ResolveTelekineticImpact(Factors, Invulnerable) == TelekineticImpact{} &&
				   ResolveTelekineticImpact(Factors, Filtered) == TelekineticImpact{};
		// A zero factor sends no hit and drains no stamina.
		Correct &= ResolveTelekineticImpact({}, Contact(Target)) == TelekineticImpact{};
	}
	return Expect("other bodies, corpses, invulnerable targets, filtered contacts and zero factors take no impact", Correct);
}

bool CheckDifficulty()
{
	bool Correct = true;
	const float Expected[]{0.1f, 0.2f, 0.3f, 0.4f};
	for (u32 Difficulty = 0; Difficulty < 4; ++Difficulty)
	{
		auto Player = Contact(Actor);
		Player.Difficulty = Difficulty;
		auto Bystander = Contact(Stalker);
		Bystander.Difficulty = Difficulty;
		Correct &= Factors.ForDifficulty(Difficulty) == Expected[Difficulty] &&
				   ResolveTelekineticImpact(Factors, Player).HealthFactor == Expected[Difficulty] &&
				   ResolveTelekineticImpact(Factors, Bystander).HealthFactor == 0.2f;
	}
	auto Unknown = Contact(Actor);
	Unknown.Difficulty = 4;
	Correct &= Factors.ForDifficulty(4) == 0.f && ResolveTelekineticImpact(Factors, Unknown) == TelekineticImpact{};
	return Expect("players take the factor of the current difficulty and stalkers take the stalker factor", Correct);
}

bool CheckStamina()
{
	const auto Drained = DrainedStamina(0.5f, 0.2f);
	return Expect("stamina pays for the impact only while it exceeds the loss", Drained && *Drained > 0.29f && *Drained < 0.31f && !DrainedStamina(0.2f, 0.2f) && !DrainedStamina(0.1f, 0.2f));
}

bool CheckLedger()
{
	TelekineticImpactLedger Ledger;
	bool Correct = Ledger.Empty() && !Ledger.Resolve(7);

	// The impact outlives the hold that threw the object and resolves at its first contact only.
	Ledger.Arm(7, Factors);
	Correct &= !Ledger.Empty() && Ledger.Resolve(7) == Factors && !Ledger.Resolve(7) && Ledger.Empty();

	// Throwing the same object again replaces its impact.
	constexpr TelekineticHitFactors Stronger{1.f, 1.f, 1.f, 1.f};
	Ledger.Arm(7, Factors);
	Ledger.Arm(7, Stronger);
	Correct &= Ledger.Resolve(7) == Stronger && !Ledger.Resolve(7);

	// A retired object drops its impact, so a later object with the same ID cannot inherit it.
	Ledger.Arm(4, Factors);
	Ledger.Arm(9, Stronger);
	Correct &= Ledger.Retire(4) && !Ledger.Retire(4) && !Ledger.Resolve(4) && Ledger.Resolve(9) == Stronger;

	// Tearing down the owner detaches every armed object once, in arm order.
	Ledger.Arm(5, Factors);
	Ledger.Arm(2, Factors);
	Ledger.Arm(5, Stronger);
	std::vector<u16> Detached;
	Ledger.Clear([&](u16 Id)
				 { Detached.push_back(Id); });
	Correct &= Detached == std::vector<u16>{5, 2} && Ledger.Empty() && !Ledger.Resolve(5) && !Ledger.Resolve(2);
	return Expect("an armed impact resolves once, re-arming replaces it, and retirement and teardown drop it", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckStruckTarget();
	Passed &= CheckGodMode();
	Passed &= CheckNoImpact();
	Passed &= CheckDifficulty();
	Passed &= CheckStamina();
	Passed &= CheckLedger();
	if (Passed)
	{
		std::puts("Telekinetic impact checks passed");
	}
	return Passed;
}
} // namespace TelekineticImpactTests
