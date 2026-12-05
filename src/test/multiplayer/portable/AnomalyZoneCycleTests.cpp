#include "../../../xrGame/AnomalyZoneCycle.h"

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
using State = AnomalyZoneState;

constexpr u32 AwakingTime = 100;
constexpr u32 BlowoutTime = 1000;
constexpr u32 AccumulateTime = 500;
// Worker clocks start at 2^32 so saved 32-bit ages can be restored.
constexpr u64 WorkerStart = (u64{1} << 32) + 200;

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
		!AnomalyZoneSchedule::Make(0, 1000, 0, WorkerStart) && !AnomalyZoneSchedule::Make(1000, 0, 0, WorkerStart));
	const auto Schedule = AnomalyZoneSchedule::Make(1000, 3000, 500, WorkerStart);
	if (!Expect("a complete schedule is accepted", Schedule.has_value()))
	{
		return false;
	}
	Passed &= Expect("the start offset shifts the enabled window from the zone's start time",
		Schedule->IsOn(WorkerStart) && Schedule->IsOn(WorkerStart + 499) && !Schedule->IsOn(WorkerStart + 500) &&
		!Schedule->IsOn(WorkerStart + 3499) && Schedule->IsOn(WorkerStart + 3500));
	Passed &= Expect("the schedule repeats every period",
		Schedule->IsOn(WorkerStart + 4000 * 1000 + 100) && !Schedule->IsOn(WorkerStart + 4000 * 1000 + 600));
	Passed &= Expect("a reading before the start counts as the start", Schedule->IsOn(WorkerStart - 1000));

	const auto Unshifted = AnomalyZoneSchedule::Make(1000, 3000, 0, 0);
	// 2^32 % 4000 == 3296, while a 32-bit reading would wrap to 0 and report enabled.
	Passed &= Expect("time since the start is not truncated to 32 bits", Unshifted && !Unshifted->IsOn(u64{1} << 32));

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

bool CheckClock()
{
	AnomalyZoneClock Clock(WorkerStart);
	bool Passed = Expect("the start instant is not advanced again", !Clock.Advance(WorkerStart) && Clock.Time() == WorkerStart);
	Passed &= Expect("a later instant reports the time since the previous advance", Clock.Advance(WorkerStart + 20) == 20u && Clock.Time() == WorkerStart + 20);
	Passed &= Expect("each instant advances once", !Clock.Advance(WorkerStart + 20));
	Passed &= Expect("an earlier reading does not move the clock back", !Clock.Advance(WorkerStart + 10) && Clock.Time() == WorkerStart + 20);
	Passed &= Expect("time after an earlier reading is counted once", Clock.Advance(WorkerStart + 60) == 40u);

	AnomalyZoneClock Long(0);
	Passed &= Expect("a gap beyond the 32-bit range reports the largest elapsed time",
		Long.Advance(u64{1} << 33) == std::numeric_limits<u32>::max() && Long.Time() == u64{1} << 33);
	return Passed;
}

// Native zones read the clock from two drivers, so an instant can be read more than once.
bool CheckRepeatedReadings()
{
	const auto Run = [](u32 Period, u32 Readings)
	{
		AnomalyZoneClock Clock(WorkerStart);
		Authority Owner(Timing());
		Owner.Cycle.Enter(State::Blowout);
		u64 Elapsed = 0;
		for (u64 Now = WorkerStart + Period; Now <= WorkerStart + 4000; Now += Period)
		{
			for (u32 Reading = 0; Reading < Readings; ++Reading)
			{
				if (const auto Step = Clock.Advance(Now))
				{
					Elapsed += *Step;
					Owner.Advance(*Step, true);
				}
			}
		}
		return std::pair{Elapsed, Owner.Cues.Explosion};
	};

	const auto Once = Run(20, 1);
	bool Passed = Expect("ticks advance the cycle by the clock's elapsed time", Once.first == 4000);
	Passed &= Expect("a repeated reading does not advance the cycle twice", Run(20, 2) == Once && Run(50, 3) == Once);
	return Passed;
}

bool CheckExposure()
{
	constexpr u32 Interval = 100;
	constexpr u64 Contact = WorkerStart + 40;

	AnomalyZoneExposure Exposure(Contact);
	bool Passed = Expect("no pulse is due before a full interval", Exposure.Take(Contact + 99, Interval) == 0);
	Passed &= Expect("a pulse is due at a full interval", Exposure.Take(Contact + 100, Interval) == 1);
	Passed &= Expect("a due pulse is taken once", Exposure.Take(Contact + 100, Interval) == 0);
	Passed &= Expect("pulses keep their phase", Exposure.Take(Contact + 250, Interval) == 1 && Exposure.Take(Contact + 300, Interval) == 1);
	Passed &= Expect("an earlier reading takes nothing", Exposure.Take(Contact, Interval) == 0 && Exposure.Take(Contact + 400, Interval) == 1);

	const auto PulsesOver = [](u32 Step)
	{
		AnomalyZoneExposure Partitioned(Contact);
		u32 Pulses = 0;
		for (u64 Now = Contact + Step; Now < Contact + 1000; Now += Step)
		{
			Pulses += Partitioned.Take(Now, Interval);
		}
		return Pulses + Partitioned.Take(Contact + 1000, Interval);
	};
	Passed &= Expect("ticks and frames take one pulse per interval",
		PulsesOver(20) == 10 && PulsesOver(30) == 10 && PulsesOver(100) == 10 && PulsesOver(160) == 10);

	AnomalyZoneExposure Backlog(Contact);
	Passed &= Expect("catch-up is limited to two pulses", Backlog.Take(Contact + 10000, Interval) == 2);
	Passed &= Expect("the dropped backlog keeps the phase",
		Backlog.Take(Contact + 10099, Interval) == 0 && Backlog.Take(Contact + 10100, Interval) == 1);

	AnomalyZoneExposure Unpaced(Contact);
	Passed &= Expect("a zero interval takes no pulses", Unpaced.Take(Contact + 1000, 0) == 0);
	return Passed;
}

// Owner of a map worker zone: enters each request while the advance is running.
struct ImmediateOwner
{
	AnomalyZoneCycle Cycle;
	std::vector<AnomalyZoneAdvance> Steps;
	std::vector<State> Requests;
	CueTally Cues;
	std::optional<State> Override;

	explicit ImmediateOwner(const AnomalyZoneTiming& Value) : Cycle(Value) {}

	void Advance(u32 Elapsed, bool Active)
	{
		Steps.clear();
		Cycle.AdvanceThrough(Elapsed, Active, [&](const AnomalyZoneAdvance& Step) {
			Steps.push_back(Step);
			Cues.Add(Step);
		}, [&](State Requested) {
			Requests.push_back(Requested);
			Cycle.Enter(Override.value_or(Requested));
		});
	}
};

bool CheckDeferredOwner()
{
	AnomalyZoneCycle Cycle(Timing());
	Cycle.Enter(State::Awaking);
	std::vector<State> Requests;
	int Handled = 0;
	const auto Run = [&](u32 Elapsed) {
		Cycle.AdvanceThrough(Elapsed, true, [&](const AnomalyZoneAdvance&) { ++Handled; }, [&](State Requested) { Requests.push_back(Requested); });
	};
	Run(150);
	bool Passed = Expect("a deferred owner handles one step per advance", Handled == 1 && Cycle.State() == State::Awaking);
	Passed &= Expect("a deferred owner is asked once", Requests == std::vector{State::Blowout});
	Run(20);
	Passed &= Expect("a deferred request is not repeated", Requests.size() == 1 && Handled == 2);
	Cycle.Enter(State::Blowout);
	Passed &= Expect("the deferred entry keeps the time past the request", Cycle.StateTime() == 70);
	return Passed;
}

bool CheckImmediateCarry()
{
	ImmediateOwner Owner(Timing());
	Owner.Cycle.Enter(State::Awaking);
	Owner.Advance(120, true);
	bool Passed = Expect("an immediate owner handles each state the advance covers",
		Owner.Steps.size() == 2 && Owner.Steps[0].State == State::Awaking && Owner.Steps[0].Window.Ends &&
		Owner.Steps[1].State == State::Blowout && Owner.Steps[1].Window.Crosses(0) && Owner.Steps[1].Window.Crosses(19) &&
		!Owner.Steps[1].Window.Crosses(20));
	Passed &= Expect("the carried time stays in the entered state", Owner.Cycle.State() == State::Blowout && Owner.Cycle.StateTime() == 20);
	Passed &= Expect("a cue at the start of the entered state fires on the same advance", Owner.Cues.Particles == 1);
	return Passed;
}

bool CheckImmediatePartitions()
{
	const auto Run = [](u32 Step) {
		ImmediateOwner Owner(Timing());
		Owner.Cycle.Enter(State::Blowout);
		for (u32 Time = 0; Time < 4000; Time += Step)
		{
			Owner.Advance(Step, true);
		}
		return std::tuple{Owner.Cues, Owner.Cycle.State(), Owner.Cycle.StateTime()};
	};
	const auto Ticks = Run(20);
	bool Passed = Expect("ticks reach the expected cycle", std::get<0>(Ticks).Explosion == 3 && std::get<1>(Ticks) == State::Accumulate &&
		std::get<2>(Ticks) == 0);
	Passed &= Expect("immediate entries do not depend on how time is split", Run(80) == Ticks && Run(500) == Ticks);

	Authority Deferred(Timing());
	Deferred.Cycle.Enter(State::Blowout);
	for (u32 Time = 0; Time < 4000; Time += 20)
	{
		Deferred.Advance(20, true);
	}
	Passed &= Expect("immediate and deferred owners cross the same cues", Deferred.Cues == std::get<0>(Ticks));
	return Passed;
}

bool CheckImmediateZeroDurations()
{
	AnomalyZoneTiming Instant;
	ImmediateOwner Owner(Instant);
	Owner.Cycle.Enter(State::Blowout);
	Owner.Advance(20, true);
	bool Passed = Expect("a zero-length cycle is bounded per advance",
		Owner.Requests.size() == AnomalyZoneCycle::MaxEntriesPerAdvance && Owner.Steps.size() == AnomalyZoneCycle::MaxEntriesPerAdvance);
	Owner.Requests.clear();
	Owner.Advance(20, true);
	Passed &= Expect("a bounded cycle continues on the next advance", Owner.Requests.size() == AnomalyZoneCycle::MaxEntriesPerAdvance);
	Owner.Advance(20, false);
	Passed &= Expect("an inactive zone settles in idle", Owner.Cycle.State() == State::Idle);
	return Passed;
}

bool CheckImmediateBlowoutOnce()
{
	ImmediateOwner Owner(Timing(true));
	Owner.Cycle.Enter(State::Blowout);
	Owner.Advance(BlowoutTime + 20, true);
	return Expect("a single-blowout zone is disabled on the advance that ends its blowout",
		Owner.Requests == std::vector{State::Accumulate, State::Disabled} && Owner.Cycle.State() == State::Disabled &&
		Owner.Cues.Explosion == 1);
}

bool CheckImmediateForcedEntry()
{
	ImmediateOwner Owner(Timing());
	Owner.Override = State::Disabled;
	Owner.Cycle.Enter(State::Awaking);
	Owner.Advance(150, true);
	bool Passed = Expect("an entry other than the request continues in that state without carry",
		Owner.Cycle.State() == State::Disabled && Owner.Cycle.StateTime() == 0 && Owner.Steps.size() == 2 &&
		Owner.Steps[1].State == State::Disabled && !Owner.Steps[1].Request);
	Passed &= Expect("the forced entry clears the request", Owner.Cycle.RequestScheduled(true) == State::Idle);
	return Passed;
}
// Zone time each state receives from immediate-owner advances.
struct StateTimes
{
	ImmediateOwner Owner;
	u64 Idle = 0;
	u64 Blowout = 0;
	u64 Accumulate = 0;
	u64 Other = 0;

	explicit StateTimes(const AnomalyZoneTiming& Value) : Owner(Value) {}

	void Advance(u32 Elapsed, bool Active)
	{
		Owner.Advance(Elapsed, Active);
		for (const auto& Step : Owner.Steps)
		{
			(Step.State == State::Idle ? Idle : Step.State == State::Blowout ? Blowout : Step.State == State::Accumulate ? Accumulate : Other) +=
				Step.Elapsed;
		}
	}

	[[nodiscard]] u64 Total() const { return Idle + Blowout + Accumulate + Other; }
};

bool CheckStepElapsed()
{
	AnomalyZoneCycle Idle(Timing());
	bool Passed = Expect("an idle step takes its advance", Idle.Advance(20, false).Elapsed == 20);
	AnomalyZoneCycle Disabled(Timing());
	Disabled.Enter(State::Disabled);
	Passed &= Expect("a disabled step takes its advance", Disabled.Advance(20, false).Elapsed == 20);

	ImmediateOwner Owner(Timing());
	Owner.Cycle.Enter(State::Awaking);
	Owner.Advance(120, true);
	Passed &= Expect("an advance across a transition splits its time between the states",
		Owner.Steps.size() == 2 && Owner.Steps[0].Elapsed == AwakingTime && Owner.Steps[1].Elapsed == 20);

	AnomalyZoneCycle Deferred(Timing());
	Deferred.Enter(State::Awaking);
	Passed &= Expect("an ending step takes only the time up to its end", Deferred.Advance(150, true).Elapsed == AwakingTime);
	Passed &= Expect("time past the end waits for the entry", Deferred.Advance(20, true).Elapsed == 0);
	Deferred.Enter(State::Blowout);
	Passed &= Expect("the entered state receives the carried time", Deferred.Advance(0, true).Elapsed == 70);

	AnomalyZoneTiming Instant;
	ImmediateOwner Zero(Instant);
	Zero.Cycle.Enter(State::Blowout);
	Zero.Advance(20, true);
	bool Empty = true;
	for (const auto& Step : Zero.Steps)
	{
		Empty &= Step.Elapsed == 0;
	}
	Passed &= Expect("a zero-length state takes no time", Empty);

	ImmediateOwner Forced(Timing());
	Forced.Override = State::Disabled;
	Forced.Cycle.Enter(State::Awaking);
	Forced.Advance(150, true);
	Passed &= Expect("an entry other than the request drops the time past the request",
		Forced.Steps.size() == 2 && Forced.Steps[0].Elapsed == AwakingTime && Forced.Steps[1].Elapsed == 0);
	return Passed;
}

bool CheckStepElapsedPartitions()
{
	const auto Run = [](u32 Step, bool Active) {
		StateTimes Times(Timing());
		Times.Owner.Cycle.Enter(State::Blowout);
		for (u32 Time = 0; Time < 4000; Time += Step)
		{
			Times.Advance(Step, Active);
		}
		return std::tuple{Times.Idle, Times.Blowout, Times.Accumulate, Times.Total()};
	};
	bool Passed = true;
	for (const u32 Step : {20u, 8u, 80u, 500u})
	{
		Passed &= Expect("an active zone attributes every millisecond once", Run(Step, true) == std::tuple{u64{0}, u64{3000}, u64{1000}, u64{4000}});
		Passed &= Expect("an inactive zone attributes every millisecond once", Run(Step, false) == std::tuple{u64{2500}, u64{1000}, u64{500}, u64{4000}});
	}
	return Passed;
}

using Lift = AnomalyZoneLift;

bool CheckLiftCadence()
{
	AnomalyZoneLiftCadence Cadence(7000, 1000);
	bool Passed = Expect("objects stay lifted for the hold", Cadence.Advance(6980) == Lift{});
	Passed &= Expect("objects are released when the hold ends", Cadence.Advance(20) == Lift{true, false});
	Passed &= Expect("objects stay released through the pause", Cadence.Advance(980) == Lift{true, false});
	Passed &= Expect("objects are lifted when the pause ends", Cadence.Advance(20) == Lift{true, true});
	Passed &= Expect("a new period starts after a lift", Cadence.Advance(20) == Lift{});

	AnomalyZoneLiftCadence Backlog(7000, 1000);
	Passed &= Expect("a backlog lifts once", Backlog.Advance(20000) == Lift{true, true});
	Passed &= Expect("a backlog keeps the phase", Backlog.Advance(2999) == Lift{} && Backlog.Advance(1) == Lift{true, false} &&
		Backlog.Advance(999) == Lift{true, false} && Backlog.Advance(1) == Lift{true, true});

	AnomalyZoneLiftCadence Unpaused(1000, 0);
	Passed &= Expect("a zero pause releases and lifts at the end of the hold", Unpaused.Advance(999) == Lift{} && Unpaused.Advance(1) == Lift{true, true});
	AnomalyZoneLiftCadence Instant(0, 0);
	Passed &= Expect("a zero period releases and lifts on every advance", Instant.Advance(0) == Lift{true, true} && Instant.Advance(20) == Lift{true, true});
	return Passed;
}

bool CheckLiftPartitions()
{
	const auto Run = [](u32 Step) {
		AnomalyZoneLiftCadence Cadence(7000, 1000);
		std::vector<u32> Lifts;
		for (u32 Time = Step; Time <= 40000; Time += Step)
		{
			if (Cadence.Advance(Step).Lift)
			{
				Lifts.push_back(Time);
			}
		}
		return Lifts;
	};
	const std::vector<u32> Expected{8000, 16000, 24000, 32000, 40000};
	return Expect("lifts fall on the period however the time is split", Run(20) == Expected && Run(8) == Expected && Run(1000) == Expected);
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
	Passed &= CheckClock();
	Passed &= CheckRepeatedReadings();
	Passed &= CheckExposure();
	Passed &= CheckDeferredOwner();
	Passed &= CheckImmediateCarry();
	Passed &= CheckImmediatePartitions();
	Passed &= CheckImmediateZeroDurations();
	Passed &= CheckImmediateBlowoutOnce();
	Passed &= CheckImmediateForcedEntry();
	Passed &= CheckStepElapsed();
	Passed &= CheckStepElapsedPartitions();
	Passed &= CheckLiftCadence();
	Passed &= CheckLiftPartitions();
	return Passed ? 0 : 1;
}
