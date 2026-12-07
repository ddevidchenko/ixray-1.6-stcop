#include "../../../xrGame/Multiplayer/PseudogiantStomp.h"

#include <cmath>
#include <cstdio>

namespace PseudogiantStompTests
{
namespace
{
using namespace Multiplayer;

// The shipped pseudogiant: a kick of 0.8 from 2 m to 20 m.
constexpr StompParams Params{0.8f, 2.f, 20.f};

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

bool CheckPower()
{
	// The kick weakens linearly to nothing at the far edge of the ring.
	bool Correct = Near(StompPower(Params, 0.f), 0.8f) && Near(StompPower(Params, 10.f), 0.4f) && Near(StompPower(Params, 15.f), 0.2f);
	Correct &= StompPower(Params, 20.f) == 0.f && StompPower(Params, 30.f) == 0.f;
	// The power stays within one.
	Correct &= StompPower({3.f, 2.f, 20.f}, 0.f) == 1.f && Near(StompPower({3.f, 2.f, 20.f}, 15.f), 0.75f);
	// A ring without a far edge has no kick.
	Correct &= StompPower({0.8f, 0.f, 0.f}, 0.f) == 0.f && StompPower({0.8f, 0.f, -1.f}, 0.f) == 0.f;
	return Expect("the stomp weakens linearly with distance and stays within one", Correct);
}

bool CheckReach()
{
	// The ring includes both edges.
	bool Correct = StompReaches(Params, 2.f, false) && StompReaches(Params, 10.f, false) && StompReaches(Params, 20.f, false);
	Correct &= !StompReaches(Params, 1.99f, false) && !StompReaches(Params, 20.01f, false);
	// A target in the air is not shaken.
	Correct &= !StompReaches(Params, 10.f, true);
	return Expect("the stomp reaches targets on the ground within the authored ring", Correct);
}

StompRecoilTarget LocalPlayer(float Stamina, bool Holding)
{
	StompRecoilTarget Target;
	Target.Stamina = Stamina;
	Target.Holding = Holding;
	Target.CanDropWeapon = true;
	Target.LocalActor = true;
	return Target;
}

bool CheckRecoil()
{
	// A rested player pays the power in stamina and keeps everything.
	bool Correct = ResolveStompRecoil(0.3f, LocalPlayer(1.f, true)) == StompRecoil{0.7f, 0.f, false};
	// A tired local player may drop what they hold, by how much the power exceeds their stamina.
	const StompRecoil Tired = ResolveStompRecoil(0.5f, LocalPlayer(0.2f, true));
	Correct &= !Tired.Stamina && Near(Tired.DropChance, 0.3f) && !Tired.Kick;
	// Stamina equal to the power cannot pay it and leaves no chance to drop.
	Correct &= ResolveStompRecoil(0.5f, LocalPlayer(0.5f, true)) == StompRecoil{};
	// A tired local player with empty hands is kicked.
	Correct &= ResolveStompRecoil(0.5f, LocalPlayer(0.2f, false)) == StompRecoil{std::nullopt, 0.f, true};

	// A monster that does not drop weapons leaves stamina alone.
	StompRecoilTarget Steady = LocalPlayer(1.f, true);
	Steady.CanDropWeapon = false;
	Correct &= ResolveStompRecoil(0.3f, Steady) == StompRecoil{};
	return Expect("a stomp costs stamina, and a tired local player drops what they hold or is kicked", Correct);
}

bool CheckRecoilOwners()
{
	// A survivor on a worker and another player pay stamina but never drop or play the kick.
	StompRecoilTarget Survivor = LocalPlayer(1.f, true);
	Survivor.LocalActor = false;
	Survivor.Worker = true;
	bool Correct = ResolveStompRecoil(0.3f, Survivor) == StompRecoil{0.7f, 0.f, false};
	Survivor.Stamina = 0.2f;
	Correct &= ResolveStompRecoil(0.5f, Survivor) == StompRecoil{};
	Survivor.Holding = false;
	Correct &= ResolveStompRecoil(0.5f, Survivor) == StompRecoil{};
	StompRecoilTarget Remote = LocalPlayer(0.2f, true);
	Remote.LocalActor = false;
	Correct &= ResolveStompRecoil(0.5f, Remote) == StompRecoil{};

	// God mode protects only the local player on an ordinary level.
	StompRecoilTarget Protected = LocalPlayer(1.f, true);
	Protected.GodMode = true;
	Correct &= ResolveStompRecoil(0.3f, Protected) == StompRecoil{};
	StompRecoilTarget Exposed = LocalPlayer(1.f, true);
	Exposed.LocalActor = false;
	Exposed.Worker = true;
	Exposed.GodMode = true;
	Correct &= ResolveStompRecoil(0.3f, Exposed) == StompRecoil{0.7f, 0.f, false};
	return Expect("only the local player on an ordinary level drops, is kicked or is protected by god mode", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckPower();
	Passed &= CheckReach();
	Passed &= CheckRecoil();
	Passed &= CheckRecoilOwners();
	if (Passed)
	{
		std::puts("Pseudogiant stomp checks passed");
	}
	return Passed;
}
} // namespace PseudogiantStompTests
