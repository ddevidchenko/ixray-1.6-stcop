#include "../../../xrGame/Multiplayer/ControllerTube.h"

#include <cstdio>

namespace ControllerTubeTests
{
namespace
{
using namespace Multiplayer;

constexpr u32 Delay = 5000;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckRoles()
{
	// A single-player level simulates the tube and presents it to its own player, whose body and weapon it owns.
	bool Correct = ResolveControllerTubeRoles(true, false, true) == ControllerTubeRoles{true, false, true, true, true};
	Correct &= ResolveControllerTubeRoles(true, false, false) == ControllerTubeRoles{true, false, true, true, false};
	// A legacy multiplayer server broadcasts the cues. The target's client presents them and pushes its own body, and the
	// weapon block reaches it as a player event.
	Correct &= ResolveControllerTubeRoles(false, false, true) == ControllerTubeRoles{false, true, false, true, false};
	// A worker pushes the survivor body it simulates and broadcasts the cues. It does not block a survivor's weapon.
	Correct &= ResolveControllerTubeRoles(false, true, true) == ControllerTubeRoles{false, true, true, false, false};
	return Expect("only a single-player level presents the tube itself or turns the player's weapon on them, and the level that owns the target's body pushes it", Correct);
}

bool CheckCycle()
{
	ControllerTube Tube;
	bool Correct = !Tube.Active() && !Tube.Target();
	Tube.Start(7);
	Correct &= Tube.Active() && Tube.Target() == u16(7) && Tube.Stage() == 0;
	Correct &= Tube.AnimationEnd() == ControllerTubeStep::Glide && Tube.Stage() == 1;
	Tube.Block();
	Correct &= Tube.AnimationEnd() == ControllerTubeStep::Hit && Tube.Stage() == 2;
	Correct &= Tube.AnimationEnd() == ControllerTubeStep::Strike && Tube.Stage() == 3;
	Tube.Strike(1000);
	Correct &= Tube.AnimationEnd() == ControllerTubeStep::Finish && Tube.Active();
	// Finishing frees the target and asks to give back the weapon that the glide blocked.
	Correct &= Tube.Finish() && !Tube.Active() && !Tube.Target();
	// A second finish has nothing to give back.
	Correct &= !Tube.Finish();
	// An animation end without a tube finishes nothing new.
	Correct &= Tube.AnimationEnd() == ControllerTubeStep::Finish && !Tube.Active();
	return Expect("a tube prepares, glides, hits, strikes and finishes on successive animation ends, then gives back the blocked weapon once", Correct);
}

bool CheckAbort()
{
	// A glide whose conditions fail finishes before the weapon is blocked or the target is struck.
	ControllerTube Tube;
	Tube.Start(7);
	bool Correct = Tube.AnimationEnd() == ControllerTubeStep::Glide;
	Correct &= !Tube.Finish() && !Tube.Active() && Tube.Ready(0, Delay);

	// A monster that dies during the glide gives back the blocked weapon without striking.
	Tube.Start(9);
	Correct &= Tube.AnimationEnd() == ControllerTubeStep::Glide;
	Tube.Block();
	Correct &= Tube.Finish() && Tube.Ready(0, Delay);
	return Expect("an aborted tube frees its target, gives back only a blocked weapon and does not start the cooldown", Correct);
}

bool CheckCooldown()
{
	ControllerTube Tube;
	// A fresh controller may use its tube at once, whatever the clock reads.
	bool Correct = Tube.Ready(0, Delay) && Tube.Ready(0xFFFFFFFFu, Delay);
	Tube.Start(7);
	Tube.Strike(10000);
	(void)Tube.Finish();
	// The delay must pass strictly.
	Correct &= !Tube.Ready(10000, Delay) && !Tube.Ready(15000, Delay) && Tube.Ready(15001, Delay);
	// An earlier clock measures no time.
	Correct &= !Tube.Ready(9000, Delay);

	// The 32-bit clock may wrap between strikes.
	Tube.Start(7);
	Tube.Strike(0xFFFFF000u);
	(void)Tube.Finish();
	Correct &= !Tube.Ready(0x00000100u, Delay) && Tube.Ready(0xFFFFF000u + Delay + 1, Delay);

	// A new life of the monster starts ready with no tube.
	Tube.Start(7);
	Tube.Strike(20000);
	Tube.Reset();
	Correct &= Tube.Ready(20000, Delay) && !Tube.Active() && !Tube.Finish();
	return Expect("the tube waits strictly longer than its delay after a strike on a wrapping clock, and a new life is ready", Correct);
}

bool CheckTargetLock()
{
	// One controller at a time holds a player in its tube. A holder that no longer runs a tube on that player has let go.
	bool Correct = ControllerTubeTargetFree(std::nullopt, 3, false);
	Correct &= ControllerTubeTargetFree(u16(3), 3, true);
	Correct &= !ControllerTubeTargetFree(u16(4), 3, true);
	Correct &= ControllerTubeTargetFree(u16(4), 3, false);
	return Expect("a player held by another live tube cannot enter a second one", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckRoles();
	Passed &= CheckCycle();
	Passed &= CheckAbort();
	Passed &= CheckCooldown();
	Passed &= CheckTargetLock();
	if (Passed)
	{
		std::puts("Controller tube checks passed");
	}
	return Passed;
}
} // namespace ControllerTubeTests
