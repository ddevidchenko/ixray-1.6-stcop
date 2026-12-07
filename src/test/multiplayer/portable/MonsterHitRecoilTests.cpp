#include "../../../xrGame/Multiplayer/MonsterHitRecoil.h"

#include <cmath>
#include <cstdio>

namespace MonsterHitRecoilTests
{
namespace
{
using namespace Multiplayer;

bool Near(float Actual, float Expected)
{
	return std::fabs(Actual - Expected) < 1e-5f;
}

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

MonsterHitRecoilTarget LocalPlayer(float Stamina, bool Holding)
{
	MonsterHitRecoilTarget Target;
	Target.Stamina = Stamina;
	Target.Holding = Holding;
	Target.CanDropWeapon = true;
	Target.LocalActor = true;
	return Target;
}

bool CheckRecoil()
{
	// A rested player pays the power in stamina and keeps everything.
	bool Correct = ResolveMonsterHitRecoil(0.3f, LocalPlayer(1.f, true)) == MonsterHitRecoil{0.7f, 0.f, false};
	// A tired local player may drop what they hold, by how much the power exceeds their stamina.
	const MonsterHitRecoil Tired = ResolveMonsterHitRecoil(0.5f, LocalPlayer(0.2f, true));
	Correct &= !Tired.Stamina && Near(Tired.DropChance, 0.3f) && !Tired.Kick;
	// Stamina equal to the power cannot pay it and leaves no chance to drop.
	Correct &= ResolveMonsterHitRecoil(0.5f, LocalPlayer(0.5f, true)) == MonsterHitRecoil{};
	// A tired local player with empty hands is kicked.
	Correct &= ResolveMonsterHitRecoil(0.5f, LocalPlayer(0.2f, false)) == MonsterHitRecoil{std::nullopt, 0.f, true};

	// A monster that does not knock items out of hands leaves stamina alone.
	MonsterHitRecoilTarget Steady = LocalPlayer(1.f, true);
	Steady.CanDropWeapon = false;
	Correct &= ResolveMonsterHitRecoil(0.3f, Steady) == MonsterHitRecoil{};
	return Expect("a monster hit costs stamina, and a tired local player drops what they hold or is kicked", Correct);
}

bool CheckRecoilOwners()
{
	// A survivor on a worker and another player pay stamina but never drop or play the kick.
	MonsterHitRecoilTarget Survivor = LocalPlayer(1.f, true);
	Survivor.LocalActor = false;
	Survivor.Worker = true;
	bool Correct = ResolveMonsterHitRecoil(0.3f, Survivor) == MonsterHitRecoil{0.7f, 0.f, false};
	Survivor.Stamina = 0.2f;
	Correct &= ResolveMonsterHitRecoil(0.5f, Survivor) == MonsterHitRecoil{};
	Survivor.Holding = false;
	Correct &= ResolveMonsterHitRecoil(0.5f, Survivor) == MonsterHitRecoil{};
	MonsterHitRecoilTarget Remote = LocalPlayer(0.2f, true);
	Remote.LocalActor = false;
	Correct &= ResolveMonsterHitRecoil(0.5f, Remote) == MonsterHitRecoil{};

	// God mode protects only the local player on an ordinary level.
	MonsterHitRecoilTarget Protected = LocalPlayer(1.f, true);
	Protected.GodMode = true;
	Correct &= ResolveMonsterHitRecoil(0.3f, Protected) == MonsterHitRecoil{};
	MonsterHitRecoilTarget Exposed = LocalPlayer(1.f, true);
	Exposed.LocalActor = false;
	Exposed.Worker = true;
	Exposed.GodMode = true;
	Correct &= ResolveMonsterHitRecoil(0.3f, Exposed) == MonsterHitRecoil{0.7f, 0.f, false};
	return Expect("only the local player on an ordinary level drops, is kicked or is protected by god mode", Correct);
}

bool CheckControllerStamina()
{
	// The controller's melee drains its authored stamina hit whether or not the monster knocks items out of hands.
	MonsterHitRecoilTarget Rested = LocalPlayer(1.f, true);
	Rested.CanDropWeapon = false;
	bool Correct = ResolveControllerStaminaHit(0.25f, Rested) == ControllerStaminaHit{0.75f, false};
	// The local player keeps what they hold while the stamina left is at least the hit.
	Correct &= ResolveControllerStaminaHit(0.25f, LocalPlayer(0.5f, true)) == ControllerStaminaHit{0.25f, false};
	// Less stamina left than the hit makes the local player drop what they hold.
	const ControllerStaminaHit Tired = ResolveControllerStaminaHit(0.25f, LocalPlayer(0.3f, true));
	Correct &= Tired.Stamina && Near(*Tired.Stamina, 0.05f) && Tired.Drop;
	// Stamina never falls below zero.
	Correct &= ResolveControllerStaminaHit(0.25f, LocalPlayer(0.1f, true)) == ControllerStaminaHit{0.f, true};
	// Empty hands have nothing to drop.
	Correct &= ResolveControllerStaminaHit(0.25f, LocalPlayer(0.1f, false)) == ControllerStaminaHit{0.f, false};
	return Expect("the controller's melee drains its stamina hit, and a local player left with less drops what they hold", Correct);
}

bool CheckControllerStaminaOwners()
{
	// God mode protects only the local player on an ordinary level.
	MonsterHitRecoilTarget Protected = LocalPlayer(0.1f, true);
	Protected.GodMode = true;
	bool Correct = ResolveControllerStaminaHit(0.25f, Protected) == ControllerStaminaHit{};

	// A survivor on a worker and another player pay the stamina but never drop.
	MonsterHitRecoilTarget Survivor = LocalPlayer(0.3f, true);
	Survivor.LocalActor = false;
	Survivor.Worker = true;
	Survivor.GodMode = true;
	const ControllerStaminaHit Drained = ResolveControllerStaminaHit(0.25f, Survivor);
	Correct &= Drained.Stamina && Near(*Drained.Stamina, 0.05f) && !Drained.Drop;
	Survivor.Stamina = 0.1f;
	Correct &= ResolveControllerStaminaHit(0.25f, Survivor) == ControllerStaminaHit{0.f, false};
	MonsterHitRecoilTarget Remote = LocalPlayer(0.1f, true);
	Remote.LocalActor = false;
	Correct &= ResolveControllerStaminaHit(0.25f, Remote) == ControllerStaminaHit{0.f, false};
	return Expect("only the local player on an ordinary level drops what they hold or is protected by god mode from the controller's melee", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckRecoil();
	Passed &= CheckRecoilOwners();
	Passed &= CheckControllerStamina();
	Passed &= CheckControllerStaminaOwners();
	if (Passed)
	{
		std::puts("Monster hit recoil checks passed");
	}
	return Passed;
}
} // namespace MonsterHitRecoilTests
