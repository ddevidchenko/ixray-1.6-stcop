#include "../../../xrGame/Multiplayer/ControllerAura.h"

#include <cstdio>
#include <vector>

namespace ControllerAuraTests
{
namespace
{
using namespace Multiplayer;

constexpr ControllerAuraParams Params{20.f, 1500, 300};

struct Pulse
{
	u16 Id = 0;
	ControllerAuraPulse Kind = ControllerAuraPulse::Effector;

	bool operator==(const Pulse&) const = default;
};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

std::vector<Pulse> Advance(ControllerAuraExposures& Exposures, u32 Now)
{
	std::vector<Pulse> Pulses;
	Exposures.Advance(Now, Params, [&](u16 Id, ControllerAuraPulse Kind) { Pulses.push_back({Id, Kind}); });
	return Pulses;
}

void Measure(ControllerAuraExposures& Exposures, u32 Now, std::vector<ControllerAuraPresence> Players)
{
	Exposures.Measure(Now, Players, Params.Radius);
}

bool CheckCycle()
{
	ControllerAuraExposures Exposures;
	Measure(Exposures, 0, {{5, 10.f}});
	bool Correct = Exposures.Exposed(5);
	// The effector waits strictly longer than the hit delay, and the hit strictly longer than the effector delay.
	Correct &= Advance(Exposures, 1500).empty();
	Correct &= Advance(Exposures, 1501) == std::vector<Pulse>{{5, ControllerAuraPulse::Effector}};
	Correct &= Advance(Exposures, 1801).empty();
	Correct &= Advance(Exposures, 1802) == std::vector<Pulse>{{5, ControllerAuraPulse::Hit}};
	// The next effector counts from the previous one, so the cycle repeats every hit delay.
	Correct &= Advance(Exposures, 3001).empty();
	Correct &= Advance(Exposures, 3002) == std::vector<Pulse>{{5, ControllerAuraPulse::Effector}};
	Correct &= Advance(Exposures, 3303) == std::vector<Pulse>{{5, ControllerAuraPulse::Hit}};
	return Expect("an exposed player sees the effector after the hit delay and takes the hit after the effector delay, every hit delay", Correct);
}

bool CheckTicks()
{
	// On 20 ms ticks the hits land at the same ticks however long the player has stood inside.
	ControllerAuraExposures Exposures;
	Measure(Exposures, 0, {{5, 10.f}});
	std::vector<u32> Hits;
	std::vector<u32> Effectors;
	for (u32 Now = 20; Now <= 5000; Now += 20)
	{
		for (const Pulse& Each : Advance(Exposures, Now))
		{
			(Each.Kind == ControllerAuraPulse::Hit ? Hits : Effectors).push_back(Now);
		}
	}
	const bool Correct = Effectors == std::vector<u32>{1520, 3040, 4560} && Hits == std::vector<u32>{1840, 3360, 4880};
	return Expect("on worker ticks the effector and the hit land on the first tick past each delay", Correct);
}

bool CheckOnePhasePerUpdate()
{
	// A long gap moves one phase per update, as frames do.
	ControllerAuraExposures Exposures;
	Measure(Exposures, 0, {{5, 10.f}});
	bool Correct = Advance(Exposures, 10000) == std::vector<Pulse>{{5, ControllerAuraPulse::Effector}};
	Correct &= Advance(Exposures, 10000).empty();
	Correct &= Advance(Exposures, 10301) == std::vector<Pulse>{{5, ControllerAuraPulse::Hit}};
	Correct &= Advance(Exposures, 11501) == std::vector<Pulse>{{5, ControllerAuraPulse::Effector}};
	return Expect("an update after a gap moves the cycle by one phase", Correct);
}

bool CheckRadius()
{
	ControllerAuraExposures Exposures;
	// A player at the radius stands outside.
	Measure(Exposures, 0, {{5, 20.f}, {6, 19.9f}});
	bool Correct = !Exposures.Exposed(5) && Exposures.Exposed(6);
	// Staying inside keeps the cycle running.
	Measure(Exposures, 1000, {{6, 5.f}});
	Correct &= Advance(Exposures, 1501) == std::vector<Pulse>{{6, ControllerAuraPulse::Effector}};
	// Leaving ends the cycle, and coming back starts it over.
	Measure(Exposures, 1600, {{6, 25.f}});
	Correct &= !Exposures.Exposed(6) && Advance(Exposures, 2000).empty();
	Measure(Exposures, 2000, {{6, 5.f}});
	Correct &= Advance(Exposures, 3500).empty() && Advance(Exposures, 3501) == std::vector<Pulse>{{6, ControllerAuraPulse::Effector}};
	// A player the level no longer reports has left.
	Measure(Exposures, 4000, {});
	Correct &= !Exposures.Exposed(6) && Advance(Exposures, 9000).empty();
	return Expect("only players strictly inside the radius are exposed, and a player who leaves or goes starts over", Correct);
}

bool CheckPlayers()
{
	// Each player keeps its own cycle, and pulses come in ID order.
	ControllerAuraExposures Exposures;
	Measure(Exposures, 0, {{9, 3.f}, {4, 3.f}});
	Measure(Exposures, 500, {{9, 3.f}, {4, 3.f}, {7, 3.f}});
	bool Correct = Advance(Exposures, 1501) == std::vector<Pulse>{{4, ControllerAuraPulse::Effector}, {9, ControllerAuraPulse::Effector}};
	Correct &= Advance(Exposures, 2001) == std::vector<Pulse>{{4, ControllerAuraPulse::Hit}, {7, ControllerAuraPulse::Effector}, {9, ControllerAuraPulse::Hit}};
	// One player leaving leaves the others alone.
	Measure(Exposures, 2100, {{7, 3.f}, {9, 3.f}});
	Correct &= !Exposures.Exposed(4) && Exposures.Exposed(7) && Exposures.Exposed(9);
	Correct &= Advance(Exposures, 2302) == std::vector<Pulse>{{7, ControllerAuraPulse::Hit}};
	return Expect("players inside the aura run separate cycles, pulsing in ID order", Correct);
}

bool CheckClock()
{
	ControllerAuraExposures Exposures;
	// An earlier clock measures no time.
	Measure(Exposures, 5000, {{5, 3.f}});
	bool Correct = Advance(Exposures, 1000).empty();
	// The 32-bit clock may wrap.
	ControllerAuraExposures Wrapped;
	Measure(Wrapped, 0xFFFFFF00u, {{5, 3.f}});
	Correct &= Advance(Wrapped, 0xFFFFFF00u + 1500).empty();
	Correct &= Advance(Wrapped, 0xFFFFFF00u + 1501) == std::vector<Pulse>{{5, ControllerAuraPulse::Effector}};

	// A dead controller exposes no one.
	Exposures.Reset();
	Correct &= !Exposures.Exposed(5) && Advance(Exposures, 9000).empty();
	return Expect("the aura measures no time on an earlier clock, survives a wrap and resets on death", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckCycle();
	Passed &= CheckTicks();
	Passed &= CheckOnePhasePerUpdate();
	Passed &= CheckRadius();
	Passed &= CheckPlayers();
	Passed &= CheckClock();
	if (Passed)
	{
		std::puts("Controller aura checks passed");
	}
	return Passed;
}
} // namespace ControllerAuraTests
