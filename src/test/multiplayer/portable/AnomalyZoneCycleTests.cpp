#include "../../../xrGame/AnomalyZoneCycle.h"

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <vector>

namespace
{
using State = AnomalyZoneState;

constexpr u32 AwakingTime = 100;
constexpr u32 BlowoutTime = 1000;
constexpr u32 AccumulateTime = 500;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

AnomalyZoneTiming Timing(bool Once = false)
{
	AnomalyZoneTiming Result;
	Result.Awaking = AwakingTime;
	Result.Blowout = BlowoutTime;
	Result.Accumulate = AccumulateTime;
	Result.BlowoutOnce = Once;
	return Result;
}

// Blowout offsets like a native zone's authored cues: particles, light, sound, wind and explosion.
struct CueTally
{
	int Particles = 0;
	int Light = 0;
	int Sound = 0;
	int Wind = 0;
	int Explosion = 0;

	void Add(const AnomalyZoneAdvance& Step)
	{
		if (Step.State != State::Blowout)
		{
			return;
		}
		Particles += Step.Window.Crosses(0);
		Light += Step.Window.Crosses(250);
		Sound += Step.Window.Crosses(999);
		Wind += Step.Window.Crosses(400);
		Explosion += Step.Window.Crosses(BlowoutTime);
	}

	bool operator==(const CueTally&) const = default;
};

// Drives the cycle like a native authority: each request is applied before the next advance.
struct Authority
{
	AnomalyZoneCycle Cycle;
	std::vector<State> Requests;
	CueTally Cues;

	explicit Authority(const AnomalyZoneTiming& Value) : Cycle(Value) {}

	void Advance(u32 Elapsed, bool Active)
	{
		const auto Result = Cycle.Advance(Elapsed, Active);
		Cues.Add(Result);
		if (Result.Request)
		{
			Requests.push_back(*Result.Request);
			Cycle.Enter(*Result.Request);
		}
	}
};

bool CheckIdleAndWake()
{
	AnomalyZoneCycle Cycle(Timing());
	bool Passed = Expect("a new zone starts idle", Cycle.State() == State::Idle && Cycle.StateTime() == 0);
	const auto Idle = Cycle.Advance(1000000, true);
	Passed &= Expect("idle never ends on its own, even while active", Idle.State == State::Idle && !Idle.Request && !Idle.Window.Crosses(0));
	Passed &= Expect("idle time keeps counting", Cycle.StateTime() == 1000000);
	AnomalyZoneCycle Long(Timing());
	(void)Long.Advance(UINT32_MAX, false);
	(void)Long.Advance(UINT32_MAX, false);
	Passed &= Expect("a long idle period does not wrap its state time", Long.StateTime() == 2ull * UINT32_MAX);
	Passed &= Expect("waking an idle zone requests awaking", Cycle.Wake() == State::Awaking);
	Passed &= Expect("a pending wake is requested once", !Cycle.Wake());
	Passed &= Expect("the wake keeps idle until the request is applied", Cycle.State() == State::Idle);
	(void)Cycle.Advance(30, false);
	Cycle.Enter(State::Awaking);
	Passed &= Expect("time since the wake request carries into awaking", Cycle.State() == State::Awaking && Cycle.StateTime() == 30);
	Passed &= Expect("only an idle zone can be woken", !Cycle.Wake());
	return Passed;
}

bool CheckTransitionsAtDurations()
{
	AnomalyZoneCycle Cycle(Timing());
	Cycle.Enter(State::Awaking);
	bool Passed = Expect("awaking continues before its duration", !Cycle.Advance(AwakingTime - 1, false).Request);
	const auto Ended = Cycle.Advance(1, false);
	Passed &= Expect("awaking requests blowout when it reaches its duration", Ended.State == State::Awaking && Ended.Request == State::Blowout);
	Passed &= Expect("an ended state requests its successor once", !Cycle.Advance(20, false).Request);
	Passed &= Expect("the old state holds until the request is applied", Cycle.State() == State::Awaking);
	Cycle.Enter(State::Blowout);
	Passed &= Expect("time past the end carries into the next state", Cycle.State() == State::Blowout && Cycle.StateTime() == 20);
	Passed &= Expect("blowout continues before its duration", !Cycle.Advance(BlowoutTime - 21, true).Request);
	Passed &= Expect("blowout requests accumulation", Cycle.Advance(1, false).Request == State::Accumulate);
	Cycle.Enter(State::Accumulate);
	Passed &= Expect("an active zone blows out again after accumulating", Cycle.Advance(AccumulateTime, true).Request == State::Blowout);

	AnomalyZoneCycle Quiet(Timing());
	Quiet.Enter(State::Accumulate);
	Passed &= Expect("an inactive zone returns to idle after accumulating", Quiet.Advance(AccumulateTime + 5, false).Request == State::Idle);
	Quiet.Enter(State::Idle);
	Passed &= Expect("returning to idle carries the overshoot", Quiet.StateTime() == 5);
	return Passed;
}

bool CheckZeroDurations()
{
	auto Value = Timing();
	Value.Awaking = 0;
	Value.Accumulate = 0;
	AnomalyZoneCycle Cycle(Value);
	Cycle.Enter(State::Awaking);
	const auto Awaking = Cycle.Advance(0, false);
	bool Passed = Expect("a zero-length state ends on a paused advance", Awaking.Request == State::Blowout);
	Cycle.Enter(State::Blowout);
	(void)Cycle.Advance(BlowoutTime, true);
	Cycle.Enter(State::Accumulate);
	Passed &= Expect("zero accumulation chooses the next state from activity", Cycle.Advance(0, true).Request == State::Blowout);
	return Passed;
}

bool CheckBlowoutCues()
{
	const auto Run = [](std::initializer_list<u32> Steps)
	{
		AnomalyZoneCycle Cycle(Timing());
		Cycle.Enter(State::Blowout);
		CueTally Tally;
		for (const u32 Step : Steps)
		{
			Tally.Add(Cycle.Advance(Step, true));
		}
		return Tally;
	};
	constexpr CueTally Once{1, 1, 1, 1, 1};
	bool Passed = Expect("one advance across the blowout crosses every cue once", Run({BlowoutTime}) == Once);
	Passed &= Expect("fixed 20 ms ticks cross every cue once", Run({20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
		20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20}) == Once);
	Passed &= Expect("advances beyond the end cross no cue twice", Run({999, 1, 1, 500}) == Once);
	Passed &= Expect("a cue at zero waits for elapsed blowout time", Run({0}) == CueTally{});
	Passed &= Expect("a cue at zero is crossed by the first elapsed millisecond", Run({1}) == CueTally{1, 0, 0, 0, 0});
	Passed &= Expect("a cue is crossed when the advance reaches past it", Run({250, 1}) == CueTally{1, 1, 0, 0, 0});
	Passed &= Expect("a cue at the end is crossed when the blowout ends", Run({999, 1}) == Once);

	AnomalyZoneCycle Cycle(Timing());
	Cycle.Enter(State::Awaking);
	const auto Awaking = Cycle.Advance(AwakingTime, true);
	Passed &= Expect("every timed state reports its window up to the end",
		Awaking.State == State::Awaking && Awaking.Window.Crosses(0) && Awaking.Window.Crosses(AwakingTime) && !Awaking.Window.Crosses(AwakingTime + 1));
	Cycle.Enter(State::Blowout);
	const auto Partial = Cycle.Advance(BlowoutTime - 1, true);
	const auto Last = Cycle.Advance(5000, true);
	Passed &= Expect("an offset after the end of its state is never crossed",
		!Partial.Window.Crosses(5000) && !Last.Window.Crosses(5000) && Last.Window.Crosses(BlowoutTime));
	return Passed;
}

bool CheckCarryIntoBlowoutCues()
{
	AnomalyZoneCycle Cycle(Timing());
	Cycle.Enter(State::Awaking);
	(void)Cycle.Advance(AwakingTime + 300, true);
	Cycle.Enter(State::Blowout);
	CueTally Tally;
	Tally.Add(Cycle.Advance(0, true));
	bool Passed = Expect("carried blowout time crosses its cues on the next advance", Tally == CueTally{1, 1, 0, 0, 0});
	Tally.Add(Cycle.Advance(0, true));
	Passed &= Expect("carried cues are crossed once", Tally == CueTally{1, 1, 0, 0, 0});
	return Passed;
}

bool CheckPartitionIndependence()
{
	Authority Coarse(Timing());
	Authority Fine(Timing());
	(void)Coarse.Cycle.Wake();
	(void)Fine.Cycle.Wake();
	Coarse.Cycle.Enter(State::Awaking);
	Fine.Cycle.Enter(State::Awaking);
	for (int Tick = 0; Tick < 200; ++Tick)
	{
		Fine.Advance(20, true);
	}
	for (int Frame = 0; Frame < 50; ++Frame)
	{
		Coarse.Advance(80, true);
	}
	bool Passed = Expect("frame and tick partitions request the same states", Coarse.Requests == Fine.Requests);
	Passed &= Expect("frame and tick partitions cross the same cues", Coarse.Cues == Fine.Cues && Coarse.Cues.Explosion == 2);
	Passed &= Expect("both partitions finish in the third blowout",
		Fine.Requests == std::vector{State::Blowout, State::Accumulate, State::Blowout, State::Accumulate, State::Blowout} &&
		Fine.Cycle.State() == State::Blowout && Fine.Cycle.StateTime() == 900);
	Passed &= Expect("frame and tick partitions end in the same state and time",
		Coarse.Cycle.State() == Fine.Cycle.State() && Coarse.Cycle.StateTime() == Fine.Cycle.StateTime());
	return Passed;
}

bool CheckBlowoutOnce()
{
	Authority Zone(Timing(true));
	Zone.Cycle.Enter(State::Blowout);
	Zone.Advance(BlowoutTime, true);
	Zone.Advance(0, true);
	bool Passed = Expect("a single blowout accumulates and then disables the zone",
		Zone.Requests == std::vector{State::Accumulate, State::Disabled} && Zone.Cycle.State() == State::Disabled);
	Zone.Advance(1000000, true);
	Passed &= Expect("a disabled zone stays disabled", Zone.Requests.size() == 2 && !Zone.Cycle.Wake());
	return Passed;
}

bool CheckForcedEntries()
{
	AnomalyZoneCycle Cycle(Timing());
	Cycle.Enter(State::Blowout);
	(void)Cycle.Advance(BlowoutTime + 40, true);
	Cycle.Enter(State::Disabled);
	bool Passed = Expect("an external state change discards the pending request", Cycle.State() == State::Disabled && Cycle.StateTime() == 0);
	Cycle.Enter(State::Accumulate);
	Passed &= Expect("a stale request applied later starts without carry", Cycle.StateTime() == 0);

	AnomalyZoneCycle Repeat(Timing());
	Repeat.Enter(State::Blowout);
	CueTally Tally;
	Tally.Add(Repeat.Advance(300, true));
	Repeat.Enter(State::Blowout);
	Tally.Add(Repeat.Advance(300, true));
	Passed &= Expect("re-entering blowout restarts its cues", Tally.Particles == 2 && Tally.Light == 2 && Tally.Wind == 0);
	return Passed;
}

bool CheckSchedule()
{
	bool Passed = Expect("a schedule needs both enabled and disabled time",
		!AnomalyZoneSchedule::Make(0, 1000, 0) && !AnomalyZoneSchedule::Make(1000, 0, 0));
	const auto Schedule = AnomalyZoneSchedule::Make(1000, 3000, 500);
	if (!Expect("a complete schedule is accepted", Schedule.has_value()))
	{
		return false;
	}
	Passed &= Expect("the start offset shifts the enabled window",
		Schedule->IsOn(0) && Schedule->IsOn(499) && !Schedule->IsOn(500) && !Schedule->IsOn(3499) && Schedule->IsOn(3500));
	Passed &= Expect("the schedule repeats every period", Schedule->IsOn(4000 * 1000 + 100) && !Schedule->IsOn(4000 * 1000 + 600));

	AnomalyZoneCycle Cycle(Timing());
	Passed &= Expect("an enabled idle zone needs no scheduled change", !Cycle.RequestScheduled(true));
	Passed &= Expect("an idle zone outside its window requests disabling", Cycle.RequestScheduled(false) == State::Disabled);
	Passed &= Expect("a scheduled request is made once", !Cycle.RequestScheduled(false));
	Passed &= Expect("a pending schedule change blocks waking", !Cycle.Wake());
	Cycle.Enter(State::Disabled);
	Passed &= Expect("a disabled zone inside its window requests idle", Cycle.RequestScheduled(true) == State::Idle);

	AnomalyZoneCycle Busy(Timing());
	Busy.Enter(State::Blowout);
	Passed &= Expect("a busy zone finishes its cycle before the schedule applies", !Busy.RequestScheduled(false));
	return Passed;
}

bool CheckPause()
{
	AnomalyZoneCycle Cycle(Timing());
	Cycle.Enter(State::Blowout);
	(void)Cycle.Advance(100, true);
	const auto Paused = Cycle.Advance(0, true);
	bool Passed = Expect("a paused advance changes nothing", !Paused.Request && !Paused.Window.Crosses(99) && !Paused.Window.Crosses(100) && Cycle.StateTime() == 100);
	Passed &= Expect("the cycle keeps the window of its latest advance", !Cycle.Window().Crosses(99));
	(void)Cycle.Advance(50, true);
	Passed &= Expect("the latest window covers the latest advance", Cycle.Window().Crosses(100) && Cycle.Window().Crosses(149) && !Cycle.Window().Crosses(150));
	Cycle.Enter(State::Accumulate);
	Passed &= Expect("entering a state clears the latest window", !Cycle.Window().Crosses(0));
	return Passed;
}
} // namespace

int main()
{
	bool Passed = CheckIdleAndWake();
	Passed &= CheckTransitionsAtDurations();
	Passed &= CheckZeroDurations();
	Passed &= CheckBlowoutCues();
	Passed &= CheckCarryIntoBlowoutCues();
	Passed &= CheckPartitionIndependence();
	Passed &= CheckBlowoutOnce();
	Passed &= CheckForcedEntries();
	Passed &= CheckSchedule();
	Passed &= CheckPause();
	return Passed ? 0 : 1;
}
