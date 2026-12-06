#include "../../../xrGame/Multiplayer/GraviWaveTravel.h"

#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

namespace GraviWaveTravelTests
{
namespace
{
using namespace Multiplayer;

// The shipped burer: 76 m/s in steps of at least 2 m, aimed up to 15 m away.
constexpr GraviWaveParams Shipped{76.f, 2.f};
constexpr u16 Survivor = 7;
constexpr u16 Stalker = 9;

enum class Kind
{
	Strike,
	Pulse,
};

struct Event
{
	Kind What;
	u32 Now;
	float Travelled;
};

// Advances the wave and records what the native owner is asked to do. The wave strikes at or beyond StrikeAt.
struct Recorder
{
	std::vector<Event> Events;
	float StrikeAt = 1e9f;

	void Advance(GraviWaveTravel& Wave, u32 Now)
	{
		Wave.Advance(
			Now, Shipped,
			[&](float Travelled)
			{
				Events.push_back({Kind::Strike, Now, Travelled});
				return Travelled >= StrikeAt;
			},
			[&](float Travelled) { Events.push_back({Kind::Pulse, Now, Travelled}); });
	}

	[[nodiscard]] std::vector<Event> Take()
	{
		return std::exchange(Events, {});
	}
};

bool Near(float Actual, float Expected)
{
	return std::fabs(Actual - Expected) < 1e-3f;
}

bool Same(const std::vector<Event>& Actual, const std::vector<Event>& Expected)
{
	if (Actual.size() != Expected.size())
	{
		return false;
	}
	for (std::size_t Index = 0; Index < Actual.size(); ++Index)
	{
		if (Actual[Index].What != Expected[Index].What || Actual[Index].Now != Expected[Index].Now ||
			!Near(Actual[Index].Travelled, Expected[Index].Travelled))
		{
			return false;
		}
	}
	return true;
}

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckLaunch()
{
	GraviWaveTravel Wave;
	bool Correct = !Wave.Active() && !Wave.Target();
	Wave.Launch(1000, 10.f, Survivor);
	Correct &= Wave.Active() && Wave.Target() == Survivor && Wave.Travelled() == 0.f;

	// A launch in flight starts over from the new origin and time.
	Recorder Owner;
	Owner.Advance(Wave, 1040);
	Wave.Launch(1050, 10.f, Stalker);
	Correct &= Wave.Target() == Stalker && Wave.Travelled() == 0.f;
	(void)Owner.Take();
	Owner.Advance(Wave, 1070);
	Correct &= Owner.Take().empty();
	return Expect("a launched wave is active at its origin and aimed at its target, and a new launch starts over", Correct);
}

bool CheckSteps()
{
	GraviWaveTravel Wave;
	Recorder Owner;
	Wave.Launch(0, 15.f, Survivor);
	// 1.52 m is less than a step, so the wave holds and keeps the time.
	Owner.Advance(Wave, 20);
	bool Correct = Owner.Take().empty() && Near(Wave.Travelled(), 0.f);
	// The wave then jumps the whole distance since it last moved, after checking for a strike there.
	Owner.Advance(Wave, 40);
	Correct &= Same(Owner.Take(), {{Kind::Strike, 40, 3.04f}, {Kind::Pulse, 40, 3.04f}}) && Near(Wave.Travelled(), 3.04f);

	// One late update covers the whole elapsed time.
	GraviWaveTravel Late;
	Late.Launch(0, 15.f, Survivor);
	Owner.Advance(Late, 100);
	Correct &= Same(Owner.Take(), {{Kind::Strike, 100, 7.6f}, {Kind::Pulse, 100, 7.6f}});
	return Expect("the wave holds below a step and then jumps the distance since it last moved", Correct);
}

bool CheckStrike()
{
	GraviWaveTravel Wave;
	Recorder Owner;
	Owner.StrikeAt = 6.f;
	Wave.Launch(0, 15.f, Survivor);
	Owner.Advance(Wave, 40);
	Owner.Advance(Wave, 80);
	// The strike ends the wave where it was, without a pulse at the striking position.
	bool Correct = Same(Owner.Take(), {{Kind::Strike, 40, 3.04f}, {Kind::Pulse, 40, 3.04f}, {Kind::Strike, 80, 6.08f}});
	Correct &= !Wave.Active() && Near(Wave.Travelled(), 3.04f);
	Owner.Advance(Wave, 200);
	Correct &= Owner.Take().empty();
	return Expect("a strike ends the wave once", Correct);
}

bool CheckOvershoot()
{
	GraviWaveTravel Wave;
	Recorder Owner;
	Wave.Launch(0, 6.f, Survivor);
	Owner.Advance(Wave, 40);
	// The step that passes the aim point still moves and pulses.
	Owner.Advance(Wave, 80);
	bool Correct = Same(Owner.Take(), {{Kind::Strike, 40, 3.04f}, {Kind::Pulse, 40, 3.04f}, {Kind::Strike, 80, 6.08f}, {Kind::Pulse, 80, 6.08f}});
	// The next update ends it without waiting for a step.
	Owner.Advance(Wave, 81);
	Correct &= Owner.Take().empty() && !Wave.Active();

	// A wave exactly at its aim point keeps going.
	GraviWaveTravel Exact;
	Exact.Launch(0, 7.6f, Survivor);
	Owner.Advance(Exact, 100);
	Owner.Advance(Exact, 101);
	Correct &= Exact.Active() && Owner.Take().size() == 2;
	return Expect("the wave ends on the first update after it passes its aim point", Correct);
}

bool CheckTargetAndStop()
{
	GraviWaveTravel Wave;
	Recorder Owner;
	Wave.Launch(0, 15.f, Survivor);
	// Another object leaving the level does not matter.
	Wave.Forget(Stalker);
	bool Correct = Wave.Active();
	// The target leaving the level ends the wave, so a later object with its ID is safe.
	Wave.Forget(Survivor);
	Owner.Advance(Wave, 100);
	Correct &= !Wave.Active() && !Wave.Target() && Owner.Take().empty();

	// Stopping ends the wave, and a new launch starts again from the origin.
	Wave.Launch(200, 15.f, Stalker);
	Owner.Advance(Wave, 240);
	Wave.Stop();
	Owner.Advance(Wave, 400);
	Correct &= !Wave.Active() && Owner.Take().size() == 2;
	Wave.Launch(500, 15.f, Survivor);
	Correct &= Wave.Active() && Wave.Target() == Survivor && Wave.Travelled() == 0.f;
	Owner.Advance(Wave, 540);
	Correct &= Same(Owner.Take(), {{Kind::Strike, 540, 3.04f}, {Kind::Pulse, 540, 3.04f}});
	return Expect("a released target or a stop ends the wave, and a new launch starts over", Correct);
}

bool CheckEarlierClock()
{
	GraviWaveTravel Wave;
	Recorder Owner;
	Wave.Launch(1000, 15.f, Survivor);
	// An earlier reading is not a long wait.
	Owner.Advance(Wave, 100);
	bool Correct = Owner.Take().empty() && Wave.Active() && Wave.Travelled() == 0.f;
	Owner.Advance(Wave, 1040);
	Correct &= Same(Owner.Take(), {{Kind::Strike, 1040, 3.04f}, {Kind::Pulse, 1040, 3.04f}});
	return Expect("an earlier clock reading does not move the wave", Correct);
}

bool CheckTickTimeline()
{
	GraviWaveTravel Wave;
	Recorder Owner;
	Wave.Launch(0, 15.f, Survivor);
	u32 EndedAt = 0;
	for (u32 Now = 20; Now <= 300 && !EndedAt; Now += 20)
	{
		Owner.Advance(Wave, Now);
		if (!Wave.Active())
		{
			EndedAt = Now;
		}
	}

	std::vector<Event> Pulses;
	for (const Event& Happened : Owner.Events)
	{
		if (Happened.What == Kind::Pulse)
		{
			Pulses.push_back(Happened);
		}
	}
	// On 20 ms ticks the wave moves every second tick, passes 15 m on the fifth move and ends on the next tick.
	const bool Correct = Same(Pulses, {{Kind::Pulse, 40, 3.04f}, {Kind::Pulse, 80, 6.08f}, {Kind::Pulse, 120, 9.12f}, {Kind::Pulse, 160, 12.16f}, {Kind::Pulse, 200, 15.2f}}) && EndedAt == 220;
	return Expect("on 20 ms ticks the shipped wave moves 3.04 m every second tick until it passes its aim point", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckLaunch();
	Passed &= CheckSteps();
	Passed &= CheckStrike();
	Passed &= CheckOvershoot();
	Passed &= CheckTargetAndStop();
	Passed &= CheckEarlierClock();
	Passed &= CheckTickTimeline();
	if (Passed)
	{
		std::puts("Gravi wave travel checks passed");
	}
	return Passed;
}
} // namespace GraviWaveTravelTests
