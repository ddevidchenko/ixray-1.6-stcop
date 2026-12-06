#include "../../../xrEngine/SchedulerUpdateClock.h"
#include "../../../xrEngine/SoundEventDispatch.h"
#include "../../../xrEngine/WorkerWeatherTimeline.h"
#include "../../../xrGame/ActionDeadline.h"
#include "../../../xrGame/Multiplayer/DangerLocationTiming.h"
#include "../../../xrGame/Multiplayer/StalkerCombatTiming.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerBoundary.h"
#include "../../../xrGame/Multiplayer/WorkerGameClock.h"
#include "../../../xrGame/Multiplayer/PerceptionClock.h"
#include "../../../xrGame/Multiplayer/EnemySelectionTiming.h"
#include "../../../xrGame/Multiplayer/StalkerAuthority.h"
#include "../../../xrGame/Multiplayer/SquadTiming.h"
#include "../../../xrGame/Multiplayer/WorkerSquadEnemyDistribution.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerPlanningClock.h"
#include "../../../xrSound/SoundEventQueue.h"

#include <array>
#include <cstdio>
#include <limits>
#include <vector>

namespace WorkerFixedTickDriverTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOpPhase = [](u64) { return true; };
static_assert(WorkerFixedTickDriver::PhysicsSubstepSeconds == 1.f / 150.f);

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

using WeatherTrack = WorkerWeather::Track<int, int>;
using WeatherTimeline = WorkerWeather::Timeline<int, int>;
constexpr u64 WeatherDay = WorkerWeather::DayMilliseconds;

bool CheckWeatherCycleChanges()
{
	const WeatherTrack Clear{1, {{100, 10}, {WeatherDay - 100, 20}}};
	const WeatherTrack Cloudy{2, {{0, 30}, {200, 40}}};
	auto Weather = WeatherTimeline::Start(WeatherDay, Clear).value();
	auto State = Weather.Read();
	bool Passed = Expect("the weather cycle interpolates across midnight", State.Name == 1 && State.Cycle.Previous.Value == 20 && State.Cycle.Next.Value == 10 && State.Cycle.Weight == .5f);
	Passed &= Expect("a deferred weather request is accepted", Weather.SetCycle(Cloudy, false));
	Weather.Advance(WeatherDay + 99);
	Passed &= Expect("the active cycle stays in charge until its next keyframe", Weather.Read().Name == 1);
	Weather.Advance(WeatherDay + 100);
	State = Weather.Read();
	Passed &= Expect("the new cycle is sampled at the exact handoff time", State.Name == 2 && State.Cycle.Previous.Value == 30 && State.Cycle.Next.Value == 40 && State.Cycle.Weight == .5f);
	Passed &= Expect("an empty request leaves the active cycle intact", !Weather.SetCycle({}, true) && Weather.Read().Name == 2);
	Passed &= Expect("a forced cycle takes effect immediately", Weather.SetCycle(Clear, true));
	State = Weather.Read();
	Passed &= Expect("an exact keyframe anchors the next interval", State.Name == 1 && State.Cycle.Previous.Value == 10 && State.Cycle.Next.Value == 20 && State.Cycle.Weight == 0.f);
	return Passed;
}

bool CheckWeatherEffectDeadlines()
{
	const WeatherTrack Clear{1, {{0, 10}}};
	const WeatherTrack Cloudy{2, {{0, 20}}};
	const WeatherTrack Storm{3, {{0, 30}, {80, 40}}};
	auto Weather = WeatherTimeline::Start(WeatherDay - 20, Clear).value();
	bool Passed = Expect("a weather effect starts with the entire duration", Weather.StartEffect(Storm, 40));
	auto State = Weather.Read();
	Passed &= Expect("entry starts from the cycle and reports the projected first keyframe across midnight", State.Name == 3 && State.Effect && State.EffectWeight == 0.f && State.Remaining == 160 && State.Effect->Previous.Time == 20 && State.Cycle.Previous.Value == 10);
	Weather.Advance(WeatherDay);
	State = Weather.Read();
	Passed &= Expect("entry consumes elapsed time across midnight", State.Effect && State.EffectWeight == .5f && State.Remaining == 140);
	Passed &= Expect("a second start leaves the current effect and its deadline intact", !Weather.StartEffect(Storm, 20) && Weather.Read().Remaining == 140);
	Passed &= Expect("a deferred cycle change becomes the effect's return cycle", Weather.SetCycle(Cloudy, false) && Weather.CycleName() == 2 && Weather.Read().Name == 3);
	Weather.Advance(WeatherDay + 60);
	State = Weather.Read();
	Passed &= Expect("the authored effect keyframes interpolate in offset order", State.Effect && State.EffectWeight == 1.f && State.Effect->Weight == .5f && State.Effect->Previous.Value == 30 && State.Effect->Next.Value == 40 && State.Remaining == 80);
	Weather.Advance(500);
	State = Weather.Read();
	Passed &= Expect("rewinding time retains effect progress and resamples the day", State.Effect && State.Effect->Previous.Time == 460 && State.Effect->Weight == .5f && State.Remaining == 80);
	Weather.Advance(560);
	State = Weather.Read();
	Passed &= Expect("the effect fades back into the requested cycle", State.Effect && State.EffectWeight == .5f && State.Cycle.Previous.Value == 20 && State.Remaining == 20);
	Weather.Advance(580);
	Passed &= Expect("the last millisecond expires the effect on that tick", !Weather.Read().Effect && Weather.Read().Name == 2 && Weather.Read().Remaining == 0);

	Passed &= Expect("resuming an effect samples its remaining time immediately", Weather.StartEffect(Storm, 40, 80) && Weather.Read().Effect && Weather.Read().Effect->Weight == .5f && Weather.Read().Remaining == 80);
	Weather.Advance(WeatherDay + 580);
	Passed &= Expect("a whole environment day jump expires an active effect", !Weather.Read().Effect && Weather.Read().Name == 2);
	Passed &= Expect("another effect can be cancelled by forcing a cycle", Weather.StartEffect(Storm, 40) && Weather.SetCycle(Clear, true) && !Weather.Read().Effect && Weather.Read().Name == 1);
	Passed &= Weather.StartEffect(Storm, 40);
	Weather.StopEffect();
	Weather.StopEffect();
	Passed &= Expect("stopping an effect is safe to repeat and restores the cycle", !Weather.Read().Effect && Weather.Read().Name == 1);
	return Passed;
}

bool CheckWeatherTrackEdges()
{
	const WeatherTrack Clear{1, {{WeatherDay, 99}, {200, 30}, {0, 10}}};
	const WeatherTrack Cloudy{2, {{0, 20}}};
	const WeatherTrack Overcast{3, {{0, 40}}};
	auto Weather = WeatherTimeline::Start(100, Clear).value();
	auto State = Weather.Read();
	bool Passed = Expect("an empty initial cycle cannot start a timeline", !WeatherTimeline::Start(100, {}));
	Passed &= Expect("the authored midnight keyframe takes precedence over a 24:00 alias", State.Cycle.Previous.Value == 10 && State.Cycle.Previous.Time == 0 && State.Cycle.Next.Time == 200 && State.Cycle.Weight == .5f);

	Passed &= Weather.SetCycle(Cloudy, false);
	Passed &= Weather.SetCycle(Overcast, false);
	Weather.Advance(10);
	Weather.Advance(110);
	Passed &= Expect("a rewind rebases a pending cycle to the next active keyframe", Weather.Read().Name == 1);
	Weather.Advance(200);
	Passed &= Expect("the most recent deferred request wins", Weather.Read().Name == 3);
	Passed &= Expect("a cycle offset beyond the end of day is rejected", !Weather.SetCycle(WeatherTrack{4, {{WeatherDay + 1, 50}}}, true) && Weather.Read().Name == 3);

	const WeatherTrack Storm{4, {{80, 60}, {0, 50}}};
	Passed &= Expect("zero remaining time leaves the cycle active", !Weather.StartEffect(Storm, 40, 0) && !Weather.Read().Effect);
	Passed &= Expect("a restore past the total duration starts at the beginning", Weather.StartEffect(Storm, 0, 200) && Weather.Read().Remaining == 80 && Weather.Read().EffectWeight == 1.f);
	Weather.Advance(200);
	Passed &= Expect("a stopped environment clock holds effect progress", Weather.Read().Remaining == 80);
	Weather.Advance(279);
	Passed &= Expect("an effect with no exit fade lasts until its final keyframe deadline", Weather.Read().Effect && Weather.Read().Remaining == 1 && Weather.Read().EffectWeight == 1.f);
	Weather.Advance(280);
	Passed &= Expect("a zero fade effect returns to the cycle on the exact deadline", !Weather.Read().Effect);
	Passed &= Weather.StartEffect(WeatherTrack{5, {{40, 90}}}, 40);
	Weather.Advance(320);
	State = Weather.Read();
	Passed &= Expect("leading authored offsets extend the entry to the first effect keyframe", State.Effect && State.Effect->Previous.Time == 360 && State.EffectWeight == .5f && State.Remaining == 80);
	return Passed;
}

bool CheckWeatherAtmosphere()
{
	const WeatherTrack Clear{1, {{0, 0}}};
	const WeatherTrack Storm{2, {{0, 1}, {100, 1}}};
	const std::array<WorkerWeather::Atmosphere, 2> Descriptors{{{.2f, 100.f, 200.f, 0.f}, {.8f, 20.f, 60.f, .75f}}};
	auto Weather = WeatherTimeline::Start(0, Clear).value();
	const auto Read = [&]
	{
		return WorkerWeather::SampleAtmosphere(Weather.Read(), [&](int Key)
											   { return Descriptors[Key]; });
	};
	bool Passed = Weather.StartEffect(Storm, 40);
	Weather.Advance(10);
	Passed &= Expect("fog moves toward the effect while rain waits for the dry weather transition", Read().FogDistance == 80.f && Read().RainDensity == 0.f);
	Weather.Advance(20);
	const auto Mixed = Read();
	Passed &= Expect("the gameplay atmosphere blends the cycle and effect before a decision", Mixed.FogDensity == .5f && Mixed.FogDistance == 60.f && Mixed.FarPlane == 130.f);
	Weather.Advance(40);
	Passed &= Expect("the active effect publishes its authored atmosphere", Read().FogDensity == .8f && Read().RainDensity == .75f);
	Weather.Advance(180);
	Passed &= Expect("expiry restores the cycle atmosphere in the same sample", Read().FogDistance == 100.f && Read().RainDensity == 0.f);
	return Passed;
}

bool CheckWeatherFixedTickCadence()
{
	bool Passed = true;
	const auto Run = [&](bool CatchUp, bool Pause)
	{
		WorkerFixedTickDriver Driver(Start);
		WorkerMapClocks Clocks(0, 100.f, WeatherDay - 30, 2.f);
		auto Weather = WeatherTimeline::Start(Clocks.Environment().Time(), WeatherTrack{1, {{0, 10}}}).value();
		Passed &= Weather.StartEffect(WeatherTrack{2, {{80, 20}}}, 40);
		std::vector<std::pair<int, u64>> Decisions;
		std::vector<u64> ScriptTicks;
		const auto Boundary = [&](u64 Tick)
		{
			const auto ApplyWorld = [&]
			{
				Passed &= ScriptTicks.size() == Tick - 1;
				return true;
			};
			const auto UpdateWeather = [&]
			{
				Passed &= Clocks.Game().Time() == Tick * 2000 &&
						  Clocks.Environment().Time() == WeatherDay - 30 + Tick * 40 &&
						  Weather.Read().Remaining == 160 - Tick * 40;
				if (Tick == 4)
				{
					Passed &= Weather.SetCycle(WeatherTrack{3, {{0, 30}}}, true);
				}
				ScriptTicks.push_back(Tick);
			};
			return RunWorkerBoundary(ApplyWorld, [&]
									 { Clocks.Advance(Tick); },
									 [&]
									 { Weather.Advance(Clocks.Environment().Time()); },
									 UpdateWeather, [] { return true; });
		};
		const auto Plan = [&](u64)
		{
			Passed &= ScriptTicks.size() == Decisions.size() + 1;
			const auto State = Weather.Read();
			Decisions.emplace_back(State.Name, State.Remaining);
			return true;
		};
		auto Wall = 0ms;
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused)
		{
			Wall += Delta;
			Passed &= Driver.Advance(Start + Wall, Paused, Boundary, Plan, NoOpPhase, [](u64, u32)
									 { return true; },
									 NoOpPhase,
									 NoOpPhase,
									 NoOpPhase,
									 [](u64) {})
						  .has_value();
		};
		Advance(10ms, false);
		Passed &= Decisions.empty() && ScriptTicks.empty() && Weather.Read().Remaining == 160;
		if (CatchUp)
		{
			Advance(30ms, false);
		}
		else
		{
			Advance(10ms, false);
			Advance(20ms, false);
		}
		if (Pause)
		{
			Advance(500ms, true);
			Advance(200ms, false);
			Passed &= Decisions.size() == 2 && ScriptTicks.size() == 2 && Weather.Read().Remaining == 80;
		}
		Advance(20ms, false);
		Advance(20ms, false);
		Passed &= ScriptTicks == std::vector<u64>{1, 2, 3, 4};
		return Decisions;
	};
	const std::vector<std::pair<int, u64>> Expected{{2, 120}, {2, 80}, {2, 40}, {3, 0}};
	const auto Regular = Run(false, false);
	const auto CatchUp = Run(true, false);
	const auto Paused = Run(true, true);
	return Expect("weather runs after clocks and before decisions on regular, catch-up and paused ticks", Passed && Regular == Expected && CatchUp == Expected && Paused == Expected);
}

bool CheckWeatherRejectedBoundary()
{
	WorkerFixedTickDriver Driver(Start);
	WorkerMapClocks Clocks(0, 1.f, 0, 2.f);
	auto Weather = WeatherTimeline::Start(0, WeatherTrack{1, {{0, 10}}}).value();
	const bool Started = Weather.StartEffect(WeatherTrack{2, {{100, 20}}}, 0);
	std::vector<u64> Decisions;
	std::vector<u64> ScriptTicks;
	const auto Result = Driver.Advance(Start + 40ms, false, [&](u64 Tick)
									   { return RunWorkerBoundary([&]
																  { return Tick != 2; },
																  [&]
																  { Clocks.Advance(Tick); },
																  [&]
																  { Weather.Advance(Clocks.Environment().Time()); },
																  [&]
																  { ScriptTicks.push_back(Tick); }, [] { return true; }); },
									   [&](u64 Tick)
									   {
		Decisions.push_back(Tick);
		return true; },
									   NoOpPhase,
									   [](u64, u32)
									   { return true; },
									   NoOpPhase,
									   NoOpPhase,
									   NoOpPhase,
									   [](u64) {});
	return Expect("a rejected boundary retains the last accepted weather sample and cannot feed decisions", Started && !Result && ScriptTicks == std::vector<u64>{1} && Decisions == ScriptTicks && Clocks.Environment().Time() == 40 && Weather.Read().Remaining == 60);
}

bool CheckWorkerClockCadence()
{
	constexpr u64 Day = 86400000;
	constexpr u64 StartEnvironmentTime = Day - 120;
	constexpr u64 StartGameTime = 63113936400000;
	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		WorkerFixedTickDriver Driver(Start);
		WorkerMapClocks Clocks(StartGameTime, 10.f, StartEnvironmentTime, 3.f);
		std::chrono::milliseconds Wall{};
		std::vector<u64> EnvironmentTimes;
		u64 DeadlineTick = 0;
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			return Driver.Advance(Start + Wall, Paused, [&](u64 Tick) {
				Valid &= Clocks.Game().Time() == StartGameTime + (Tick - 1) * 200;
				Valid &= Clocks.Environment().Time() == StartEnvironmentTime + (Tick - 1) * 60;
				Clocks.Advance(Tick);
				return true;
			}, [&](u64 Tick) {
				EnvironmentTimes.push_back(Clocks.Environment().Time());
				if (!DeadlineTick && Clocks.Game().Time() - StartGameTime >= 1000)
				{
					DeadlineTick = Tick;
				}
				return true;
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [&](u64 Tick) {
				Valid &= Clocks.Game().Time() == StartGameTime + Tick * 200;
				Valid &= Clocks.Environment().Time() == StartEnvironmentTime + Tick * 60;
			}).has_value();
		};

		constexpr auto Duration = 160ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 80ms)
			{
				Valid &= Advance(3000ms, true);
				Valid &= Advance(2000ms, false);
				Valid &= Clocks.Game().Time() == StartGameTime + 800 &&
					Clocks.Environment().Time() == Day + 120 && EnvironmentTimes.size() == 4;
			}
			Valid &= Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		Valid &= DeadlineTick == 5;
		return EnvironmentTimes;
	};

	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(80ms, true);
	const std::vector<u64> Expected{Day - 60, Day, Day + 60, Day + 120, Day + 180, Day + 240, Day + 300, Day + 360};
	return Expect("both clocks keep their own rates and the same tick times through midnight, catch-up and pauses",
		Valid && Regular == Expected && Regular == CatchUp && Regular == Paused);
}

bool CheckWorkerEnvironmentClockChanges()
{
	WorkerMapClocks Clocks(100000, .125f, 20000, .375f);
	auto& Game = Clocks.Game();
	auto& Environment = Clocks.Environment();
	Clocks.Advance(1);
	bool Passed = Expect("game and environment clocks keep separate anchors and factors",
		Game.StartTime() == 100000 && Environment.StartTime() == 20000 &&
		Game.Time() == 100002 && Environment.Time() == 20007 && Game.Factor() == .125f && Environment.Factor() == .375f);

	Environment.SetFactor(.125f);
	Passed &= Expect("an environment factor change preserves its time and the game factor",
		Environment.Time() == 20007 && Game.Time() == 100002 && Game.Factor() == .125f);
	Clocks.Advance(2);
	Passed &= Expect("the environment carries its own fraction across a rate change",
		Environment.Time() == 20010 && Game.Time() == 100005);
	Game.SetFactor(.375f);
	Clocks.Advance(3);
	Passed &= Expect("a game factor change leaves the environment clock's rate in effect",
		Environment.Time() == 20012 && Environment.Factor() == .125f && Game.Time() == 100012);

	Environment.SetTime(40000, 0.f);
	Clocks.Advance(4);
	Clocks.Advance(4);
	Clocks.Advance(3);
	Passed &= Expect("an explicit environment time and zero rate freeze only that clock",
		Environment.Time() == 40000 && Game.Time() == 100020);
	Game.SetTime(150000, 10.f);
	Environment.SetFactor(.125f);
	Clocks.Advance(5);
	Passed &= Expect("either clock can resume or jump without resetting the other's tick baseline",
		Environment.Time() == 40002 && Game.Time() == 150200);
	Game.SetTime(130000, 0.f);
	Clocks.Advance(6);
	Passed &= Expect("a frozen game clock leaves the environment running and keeps its fraction",
		Game.Time() == 130000 && Environment.Time() == 40005);
	return Passed;
}

bool CheckWorkerGameClockFactorChanges()
{
	constexpr u64 CalendarStart = 63113936400000;
	WorkerGameClock Clock(CalendarStart, .125f);
	Clock.Advance(1);
	bool Passed = Expect("one fractional tick preserves the integer calendar anchor",
		Clock.Time() == CalendarStart + 2 && Clock.StartTime() == CalendarStart);
	Clock.SetFactor(.375f);
	Passed &= Expect("a factor change preserves the current game time and rebases its start",
		Clock.Time() == CalendarStart + 2 && Clock.StartTime() == CalendarStart + 2 && Clock.Factor() == .375f);
	Clock.Advance(2);
	Clock.Advance(2);
	Clock.Advance(1);
	Passed &= Expect("only the next tick uses the new factor and the fraction survives the change",
		Clock.Time() == CalendarStart + 10);
	Clock.SetFactor(0.f);
	Clock.Advance(3);
	Passed &= Expect("a zero game-time factor freezes game time on active ticks", Clock.Time() == CalendarStart + 10);
	Clock.SetTime(CalendarStart + 4000, 10.f);
	Passed &= Expect("an explicit calendar jump takes effect at the current tick",
		Clock.Time() == CalendarStart + 4000 && Clock.StartTime() == Clock.Time());
	Clock.Advance(4);
	Passed &= Expect("only future ticks advance the explicitly rebased calendar", Clock.Time() == CalendarStart + 4200);

	Clock.SetFactor(-1.f);
	Clock.SetFactor(std::numeric_limits<f32>::infinity());
	Clock.SetTime(0, std::numeric_limits<f32>::quiet_NaN());
	Clock.Advance(5);
	Passed &= Expect("invalid rates leave the running calendar and its rate in effect",
		Clock.Time() == CalendarStart + 4400 && Clock.Factor() == 10.f);
	return Passed;
}

bool CheckWorkerGameClockLimits()
{
	constexpr u64 LastGameTime = (std::numeric_limits<u64>::max)();
	WorkerGameClock NearEnd(LastGameTime - 100, 10.f);
	NearEnd.Advance(1);
	NearEnd.Advance(2);
	bool Passed = Expect("advancing past the integer calendar limit cannot wrap the clock", NearEnd.Time() == LastGameTime);

	WorkerGameClock LargeScale(0, (std::numeric_limits<f32>::max)());
	LargeScale.Advance(1);
	Passed &= Expect("large finite rates saturate before converting to integer time", LargeScale.Time() == LastGameTime);

	WorkerGameClock InvalidRate(1000, std::numeric_limits<f32>::quiet_NaN());
	InvalidRate.Advance(1);
	Passed &= Expect("an invalid initial rate starts with a frozen game clock",
		InvalidRate.Time() == 1000 && InvalidRate.Factor() == 0.f);
	return Passed;
}

bool CheckWorkerGameClockFailedBoundary()
{
	WorkerFixedTickDriver Driver(Start);
	WorkerMapClocks Clocks(32000, 10.f, 18000, 3.f);
	bool SawFailure = false;
	const auto Update = Driver.Advance(Start + 80ms, false, [&](u64 Tick) {
		if (Tick == 2)
		{
			SawFailure = true;
			return false;
		}
		Clocks.Advance(Tick);
		return true;
	}, NoOpPhase, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {});
	return Expect("a refused boundary spends neither game time nor environment time",
		SawFailure && !Update && Driver.CompletedTick() == 1 && Clocks.Game().Time() == 32200 &&
		Clocks.Environment().Time() == 18060);
}

bool CheckSchedulerHandoff()
{
	SchedulerUpdateClock Clock;
	bool Passed = Expect("legacy frame turns read the frame clock before worker ownership",
		Clock.FrameUpdateTime(3900) == 3900 && Clock.CurrentTime(3900) == 3900 &&
		!Clock.AdvanceFixedStep(20));
	Passed &= Expect("one worker takes over the scheduler at its current time",
		Clock.BeginFixedStep(4000) && !Clock.BeginFixedStep(8000) &&
		!Clock.FrameUpdateTime(7000) && Clock.CurrentTime(7000) == 4000);
	Passed &= Expect("only the worker advances scheduling time during ownership",
		Clock.AdvanceFixedStep(20) == 4020 && Clock.AdvanceFixedStep(20) == 4040 &&
		!Clock.FrameUpdateTime(12000) && Clock.CurrentTime(12000) == 4040);
	Clock.EndFixedStep(12000);
	Passed &= Expect("returning to frame turns preserves pending scheduler delays",
		Clock.FrameUpdateTime(12000) == 4040 && Clock.FrameUpdateTime(12015) == 4055 && !Clock.AdvanceFixedStep(20));
	Passed &= Expect("a second worker resumes from the scheduler time after handoff",
		Clock.BeginFixedStep(12100) && Clock.AdvanceFixedStep(20) == 4160);
	return Passed;
}

bool CheckFrameSquadGrenadeTiming()
{
	SquadUpdateTiming Squad;
	bool Passed = Expect("ordinary squad updates keep their one-second frame cadence",
		!Squad.TryBegin(PerceptionClock(999)) && Squad.TryBegin(PerceptionClock(1000)) &&
		!Squad.TryBegin(PerceptionClock(1000)) && !Squad.TryBegin(PerceptionClock(1999)) &&
		Squad.TryBegin(PerceptionClock(2000)));

	const GrenadeReactionTiming Reaction(PerceptionClock(1000), 1400);
	Passed &= Expect("ordinary grenade reactions use frame time and the current native fuse",
		Reaction.Due(PerceptionClock(1000), 0) && !Reaction.Due(PerceptionClock(1019), 20) &&
		Reaction.Due(PerceptionClock(1020), 20) &&
		Reaction.FriendlyAlarm(PerceptionClock(1100), 1400) == GrenadeAlarmDelay{1300, 1800} &&
		Reaction.FriendlyAlarm(PerceptionClock(1100), 1200) == GrenadeAlarmDelay{1100, 1600} &&
		Reaction.FriendlyAlarm(PerceptionClock(1401), 1400) == GrenadeAlarmDelay{1000, 1500});
	return Passed;
}

bool CheckWorkerSquadGrenadeTiming()
{
	struct Observations
	{
		std::vector<u64> SquadUpdates;
		u64 ReactionTick = 0;
		std::optional<GrenadeAlarmDelay> Alarm;
		bool operator==(const Observations&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		constexpr u64 DetectedTick = 49;
		constexpr u32 ReactionDelay = 21;
		WorkerFixedTickDriver Driver{Start};
		SquadUpdateTiming Squad;
		std::optional<GrenadeReactionTiming> Detected;
		std::optional<GrenadeReactionTiming> Assigned;
		u32 NativeDeadline = 0;
		Observations Result;
		std::chrono::milliseconds Wall{};
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			const u32 FrameTime = static_cast<u32>(Wall.count());
			return Driver.Advance(Start + Wall, Paused, NoOpPhase, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Driver.Authority());
				if (Squad.TryBegin(Clock))
				{
					Result.SquadUpdates.push_back(Tick);
					Valid &= !Squad.TryBegin(Clock);
					if (Detected)
					{
						Assigned = Detected;
						Detected.reset();
					}
				}
				if (Tick == DetectedTick)
				{
					NativeDeadline = FrameTime + 140;
					Detected.emplace(Clock, NativeDeadline);
					Valid &= Detected->Due(Clock, 0);
				}
				if (Assigned && Assigned->Due(Clock, ReactionDelay))
				{
					Result.ReactionTick = Tick;
					Result.Alarm = Assigned->FriendlyAlarm(Clock, NativeDeadline);
					Assigned.reset();
				}
				return true;
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {}).has_value();
		};

		constexpr auto Duration = 2080ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 1000ms)
			{
				Valid &= Advance(3000ms, true);
				Valid &= Advance(5000ms, false);
				const auto Clock = PerceptionClock::Worker(static_cast<u32>(Wall.count()), &Driver.Authority());
				Valid &= Driver.CompletedTick() == 50 && Assigned && !Assigned->Due(Clock, ReactionDelay) &&
					Assigned->FriendlyAlarm(Clock, NativeDeadline) == GrenadeAlarmDelay{1120, 1620};
			}
			Valid &= Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return Result;
	};

	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(20ms, true);
	const Observations Expected{{50, 100}, 51, GrenadeAlarmDelay{1100, 1600}};
	return Expect("worker squads assign and consume grenade reactions at the same tick ages through catch-up and pause",
		Valid && Regular == Expected && CatchUp == Expected && Paused == Expected);
}

bool CheckWrappedPerceptionTime()
{
	// Legacy 32-bit timers read frame time on ordinary levels and tick milliseconds on workers.
	const bool Ordinary = PerceptionClock(1234).WrappedTime() == 1234 && PerceptionClock(0).WrappedTime() == 0;
	const bool Unstarted = PerceptionClock::Worker(5000, nullptr).WrappedTime() == 0;

	struct Observations
	{
		u64 Fired = 0;
		bool operator==(const Observations&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		constexpr u64 StartTick = 10;
		constexpr u32 Interval = 1000;
		WorkerFixedTickDriver Driver{Start};
		const auto& Authority = Driver.Authority();
		std::optional<u32> Started;
		Observations Result;
		std::chrono::milliseconds Wall{};
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			const u32 FrameTime = static_cast<u32>(7000 + Wall.count());
			const bool Advanced = Driver.Advance(Start + Wall, Paused, NoOpPhase, [&](u64 Tick) {
				const u32 Now = PerceptionClock::Worker(FrameTime, &Authority).WrappedTime();
				Valid &= Now == Tick * 20;
				if (Tick == StartTick)
				{
					Started = Now;
				}
				// The comparison monster states use for their deadlines.
				else if (Started && !Result.Fired && *Started + Interval < Now)
				{
					Result.Fired = Tick;
				}
				return true;
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {}).has_value();
			Valid &= Advanced && PerceptionClock::Worker(FrameTime, &Authority).WrappedTime() == Driver.CompletedTick() * 20;
		};

		constexpr auto Duration = 1400ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 600ms)
			{
				Advance(3000ms, true);
				Advance(5000ms, false);
			}
			Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return Result;
	};

	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(20ms, true);
	const Observations Expected{61};
	return Expect("wrapped perception time is frame time on ordinary levels and tick time on workers through catch-up and pause",
		Ordinary && Unstarted && Valid && Regular == Expected && CatchUp == Expected && Paused == Expected);
}

bool CheckWorkerGrenadeAlarmEdges()
{
	WorkerFixedTickDriver Driver{Start};
	const auto& Authority = Driver.Authority();
	const auto AtDetection = PerceptionClock::Worker(1000, &Authority);
	constexpr u32 NoFuse = GrenadeReactionTiming::NoFuseDeadline;
	const GrenadeReactionTiming Active(AtDetection, 1040);
	const GrenadeReactionTiming Unarmed(AtDetection, NoFuse);

	bool Passed = Expect("a live worker fuse keeps its delay while frame time moves ahead of the next tick",
		Active.FriendlyAlarm(PerceptionClock::Worker(9000, &Authority), 1040) == GrenadeAlarmDelay{1040, 1540});
	Passed &= Expect("a missing or cancelled native fuse supplies no delayed worker alarm",
		!Unarmed.FriendlyAlarm(AtDetection, NoFuse) && !Active.FriendlyAlarm(AtDetection, NoFuse));

	const auto Advance = [&](std::chrono::milliseconds Offset) {
		return Driver.Advance(Start + Offset, false, NoOpPhase, NoOpPhase, NoOpPhase,
			[](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {}).has_value();
	};
	const bool ReachedFuse = Advance(40ms);
	const auto AtFuse = PerceptionClock::Worker(10000, &Authority);
	const bool PastFuse = Advance(60ms);
	const auto AfterFuse = PerceptionClock::Worker(10000, &Authority);
	Passed &= Expect("worker fuse estimates clamp to zero at and after the expected detonation",
		ReachedFuse && PastFuse && Active.FriendlyAlarm(AtFuse, 1040) == GrenadeAlarmDelay{1000, 1500} &&
		Active.FriendlyAlarm(AfterFuse, 1040) == GrenadeAlarmDelay{1000, 1500});

	const auto AtLongFuse = PerceptionClock::Worker(0, &Authority);
	const GrenadeReactionTiming Long(AtLongFuse, NoFuse - 1);
	Passed &= Expect("large worker fuse estimates keep the configured alarm spread without wrapping",
		Long.FriendlyAlarm(AtLongFuse, NoFuse - 1) == GrenadeAlarmDelay{NoFuse - 500, NoFuse});
	return Passed;
}

bool CheckFrameSquadDeathReaction()
{
	const SquadReactionTiming Reported(PerceptionClock(4100));
	const auto Assigned = Reported;
	return Expect("ordinary squad wound and death reactions wait two seconds from the report",
		!Assigned.Due(PerceptionClock(6099), MemberDeathReactionDelay) &&
		Assigned.Due(PerceptionClock(6100), MemberDeathReactionDelay) &&
		Assigned.Due(PerceptionClock(6101), MemberDeathReactionDelay));
}

bool CheckWorkerSquadDeathReaction()
{
	struct Observations
	{
		u64 Assigned = 0;
		std::vector<u64> Reactions;
		bool AdvanceSucceeded = true;
		bool PausePreserved = true;
		bool operator==(const Observations&) const = default;
	};

	const auto Sample = [](std::chrono::milliseconds FrameSize, bool Pause, u64 EligibleTick) {
		WorkerFixedTickDriver Driver{Start};
		SquadUpdateTiming Squad;
		std::optional<SquadReactionTiming> Reported;
		std::optional<SquadReactionTiming> Assigned;
		Observations Result;
		std::chrono::milliseconds Wall{};
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			const u32 FrameTime = static_cast<u32>(Wall.count());
			return Driver.Advance(Start + Wall, Paused, NoOpPhase, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Driver.Authority());
				if (Squad.TryBegin(Clock) && Reported && Tick >= EligibleTick)
				{
					Assigned = Reported;
					Reported.reset();
					Result.Assigned = Tick;
				}
				if (Assigned && Assigned->Due(Clock, MemberDeathReactionDelay))
				{
					Result.Reactions.push_back(Tick);
					Assigned.reset();
				}
				return true;
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, [&](u64 Tick) {
				if (Tick == 2)
				{
					Reported.emplace(PerceptionClock::Worker(FrameTime, &Driver.Authority()));
				}
				return true;
			}, [](u64) {}).has_value();
		};

		constexpr auto Duration = 3120ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 2000ms)
			{
				Result.AdvanceSucceeded &= Advance(3000ms, true);
				Result.AdvanceSucceeded &= Advance(5000ms, false);
				const auto Clock = PerceptionClock::Worker(static_cast<u32>(Wall.count()), &Driver.Authority());
				Result.PausePreserved = Driver.CompletedTick() == 100 && Assigned && !Assigned->Due(Clock, MemberDeathReactionDelay);
			}
			Result.AdvanceSucceeded &= Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return Result;
	};

	const auto Regular = Sample(20ms, false, 1);
	const auto CatchUp = Sample(80ms, false, 1);
	const auto Paused = Sample(20ms, true, 1);
	const Observations Expected{50, {102}};
	bool Passed = Expect("worker reaction delay is measured from the report in ResolveAndCommit",
		Regular == Expected);
	Passed &= Expect("worker reports and deadlines retain their tick ages during catch-up",
		CatchUp == Expected);
	Passed &= Expect("pausing a worker preserves the age of an already assigned reaction",
		Paused == Expected);
	const auto LateAssignment = Sample(80ms, false, 150);
	Passed &= Expect("a reaction already past its deadline is due on its assignment tick",
		LateAssignment == Observations{150, {150}});
	return Passed;
}

bool CheckDangerLocationRefresh()
{
	DangerLocationTiming Warning(60);
	Warning.Start(PerceptionClock(1000));
	Warning.Refresh(PerceptionClock(1040), DangerLocationTiming(20));
	bool Passed = Expect("a shorter repeated warning restarts the previous duration",
		Warning.CoverFactor(PerceptionClock(1040)) == 0.f &&
		Warning.CoverFactor(PerceptionClock(1070)) == 0.5f &&
		Warning.CoverFactor(PerceptionClock(1100)) == 1.f &&
		!Warning.Retained(PerceptionClock(1101)));
	Warning.Refresh(PerceptionClock(1120), DangerLocationTiming(100));
	Passed &= Expect("a longer repeated warning extends the duration from its newest stamp",
		Warning.CoverFactor(PerceptionClock(1170)) == 0.5f &&
		Warning.Retained(PerceptionClock(1220)) &&
		!Warning.Retained(PerceptionClock(1221)));
	Passed &= Expect("a registered source retains its location after the cover penalty has ended",
		Warning.Retained(PerceptionClock(1221), true) && !Warning.CoverFactor(PerceptionClock(1221)) &&
		!Warning.Retained(PerceptionClock(1221), false));
	DangerLocationTiming Instant(0);
	Instant.Start(PerceptionClock(2000));
	Passed &= Expect("a zero-duration warning is neutral at its stamp and expires afterwards",
		!Instant.CoverFactor(PerceptionClock(2000)) &&
		Instant.Retained(PerceptionClock(2000)) && !Instant.Retained(PerceptionClock(2001)));
	return Passed;
}

bool CheckWorkerDangerLocationCadence()
{
	struct Observation
	{
		u64 Tick;
		std::optional<float> CoverFactor;
		bool Retained;
		bool operator==(const Observation&) const = default;
	};

	struct Result
	{
		std::vector<Observation> Observations;
		std::vector<u64> RemovedAt;
		bool SchedulerSawRemoval = false;
	};

	bool Valid = true;
	const auto Sample = [&](std::initializer_list<std::pair<std::chrono::milliseconds, bool>> Frames) {
		WorkerFixedTickDriver Driver{Start};
		DangerLocationTiming Warning(40);
		bool HasLocation = false;
		Result Sampled;
		for (const auto& [Frame, Paused] : Frames)
		{
			const auto FrameTime = static_cast<u32>(1000 + Frame.count());
			const auto PreviousCount = Sampled.Observations.size();
			Valid &= Driver.Advance(Start + Frame, Paused, NoOpPhase, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Driver.Authority());
				return RunWorkerStalkerDecisions([&] {
					if (HasLocation && !Warning.Retained(Clock))
					{
						Sampled.RemovedAt.push_back(Tick);
						HasLocation = false;
					}
				}, [] {}, [] {}, [&] {
					if (Tick == 1)
					{
						Warning.Start(Clock);
						HasLocation = true;
					}
					Sampled.Observations.push_back({Tick, Warning.CoverFactor(Clock), Warning.Retained(Clock)});
					if (Tick == 4)
					{
						Sampled.SchedulerSawRemoval = !HasLocation;
					}
					return true;
				}, [] {}, [] {});
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {}).has_value();
			if (Paused)
			{
				const auto Clock = PerceptionClock::Worker(FrameTime, &Driver.Authority());
				Valid &= Sampled.Observations.size() == PreviousCount && Warning.CoverFactor(Clock) == 0.5f &&
					Warning.Retained(Clock);
			}
		}
		return Sampled;
	};

	const auto Regular = Sample({{20ms, false}, {40ms, false}, {60ms, false}, {80ms, false}, {100ms, false}});
	const auto CatchUp = Sample({{80ms, false}, {100ms, false}});
	const auto Paused = Sample({{40ms, false}, {8000ms, true}, {16000ms, true}, {16000ms, false}, {16060ms, false}});
	const std::vector<Observation> Expected{
		{1, 0.f, true}, {2, 0.5f, true}, {3, 1.f, true}, {4, std::nullopt, false}, {5, std::nullopt, false}};
	bool Passed = Expect("cover decay and inclusive expiry use the same tick ages through catch-up and pauses",
		Valid && Regular.Observations == Expected && CatchUp.Observations == Expected && Paused.Observations == Expected);
	const auto PrunedBeforeScheduler = [](const Result& Sampled) {
		return Sampled.RemovedAt == std::vector<u64>{4} && Sampled.SchedulerSawRemoval;
	};
	Passed &= Expect("fixed decisions prune expired warnings once before the scheduler",
		PrunedBeforeScheduler(Regular) && PrunedBeforeScheduler(CatchUp) && PrunedBeforeScheduler(Paused));
	return Passed;
}

struct TickVisit
{
	u64 Tick;
	u32 Step;

	bool operator==(const TickVisit&) const = default;
};

bool CheckWorkerCadence()
{
	WorkerFixedTickDriver Driver(Start);
	SchedulerUpdateClock Clock;
	if (!Clock.BeginFixedStep(4000))
	{
		return false;
	}
	std::vector<TickVisit> Visits;
	std::vector<u32> ScheduleTimes;
	bool CommittedBeforePublish = true;
	const auto ApplyBoundary = [&](u64 Tick) {
		Visits.push_back({Tick, 0});
		return true;
	};
	const auto ScheduleTick = [&](u64 Tick) {
		const auto Time = Clock.AdvanceFixedStep(WorkerFixedTickDriver::TickMilliseconds);
		if (!Time || Clock.FrameUpdateTime(9000))
		{
			return false;
		}
		ScheduleTimes.push_back(*Time);
		Visits.push_back({Tick, 1});
		return true;
	};
	const auto PrepareMovement = [&](u64 Tick) {
		Visits.push_back({Tick, 2});
		return true;
	};
	const auto PhysicsStep = [&](u64 Tick, u32 Substep) {
		Visits.push_back({Tick, Substep + 2});
		return true;
	};
	const auto Publish = [&](u64 Tick) {
		CommittedBeforePublish &= Driver.CompletedTick() == Tick;
		Visits.push_back({Tick, 6});
	};

	bool Passed = Expect("a frame with no due tick leaves scheduling and physics untouched",
		Driver.Advance(Start + 19ms, false, ApplyBoundary, ScheduleTick, PrepareMovement, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) == FixedStepClock::Update{0, 0, 19ms, 0ns} &&
		Visits.empty() && ScheduleTimes.empty());
	Passed &= Expect("a due worker tick runs the boundary, schedules and prepares once, advances three substeps and publishes after commit",
		Driver.Advance(Start + 20ms, false, ApplyBoundary, ScheduleTick, PrepareMovement, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) == FixedStepClock::Update{1, 1, 0ns, 0ns} &&
		Visits == std::vector<TickVisit>{{1, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6}} &&
		ScheduleTimes == std::vector<u32>{4020} && CommittedBeforePublish);
	Visits.clear();
	ScheduleTimes.clear();
	const auto Update = Driver.Advance(Start + 120ms, false, ApplyBoundary, ScheduleTick, PrepareMovement, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish);
	std::vector<TickVisit> Expected;
	for (u64 Tick = 2; Tick <= 5; ++Tick)
	{
		for (u32 Step = 0; Step <= 6; ++Step)
		{
			Expected.push_back({Tick, Step});
		}
	}
	Passed &= Expect("four catch-up ticks run their own full scheduler, solver and commit sequence",
		Update == FixedStepClock::Update{4, 5, 20ms, 0ns} && Visits == Expected &&
		ScheduleTimes == std::vector<u32>{4040, 4060, 4080, 4100} && CommittedBeforePublish);
	return Passed;
}

bool CheckPauseAndFailure()
{
	WorkerFixedTickDriver Driver(Start);
	int Scheduled = 0;
	int Steps = 0;
	int Published = 0;
	const auto ScheduleTick = [&](u64) { ++Scheduled; return true; };
	const auto PhysicsStep = [&](u64 Tick, u32 Substep) {
		++Steps;
		return Tick != 2 || Substep != 2;
	};
	const auto Publish = [&](u64) { ++Published; };
	const auto Advance = [&](WorkerFixedTickDriver::TimePoint Now, bool Paused = false) {
		return Driver.Advance(Now, Paused, NoOpPhase, ScheduleTick, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish);
	};
	bool Passed = Expect("pause discards partial tick debt and stops the scheduler and physics",
		Advance(Start + 35ms) == FixedStepClock::Update{1, 1, 15ms, 0ns} &&
		Advance(Start + 40ms, true) == FixedStepClock::Update{0, 1, 0ns, 0ns} &&
		Advance(Start + 2s) == FixedStepClock::Update{0, 1, 0ns, 0ns} &&
		Scheduled == 1 && Steps == 3 && Published == 1);
	Passed &= Expect("a stale outer timestamp cannot rewind worker time",
		!Advance(Start + 1999ms) && Advance(Start + 2019ms) == FixedStepClock::Update{0, 1, 19ms, 0ns});
	Passed &= Expect("a failed substep stops the worker without publishing its partial tick",
		!Advance(Start + 2020ms) && !Advance(Start + 2040ms) &&
		Scheduled == 2 && Steps == 5 && Published == 1 && Driver.CompletedTick() == 1);
	return Passed;
}
bool CheckExclusiveExecution()
{
	WorkerFixedTickDriver Driver(Start);
	int PhysicsCalls = 0;
	int Publishes = 0;
	bool NestedRejected = false;
	const auto PhysicsStep = [&](u64, u32) { ++PhysicsCalls; return true; };
	const auto Publish = [&](u64) { ++Publishes; };
	const auto NoSchedule = [](u64) { return false; };
	const auto FailedSchedule = [&](u64) {
		NestedRejected = !Driver.Advance(Start + 1s, false, NoOpPhase, NoSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish);
		return false;
	};
	bool Passed = Expect("a recursive update and a failed scheduler pass cannot advance physics or publish",
		!Driver.Advance(Start + 20ms, false, NoOpPhase, FailedSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) && NestedRejected &&
		!Driver.IsReady() && !Driver.Advance(Start + 40ms, false, NoOpPhase, NoSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) &&
		PhysicsCalls == 0 && Publishes == 0 && Driver.CompletedTick() == 0);
	WorkerFixedTickDriver Stopped(Start);
	Stopped.Stop();
	Passed &= Expect("worker teardown closes the driver before releasing callback ownership",
		!Stopped.IsReady() && !Stopped.Advance(Start + 20ms, false, NoOpPhase, NoSchedule, NoOpPhase, PhysicsStep, NoOpPhase, NoOpPhase, NoOpPhase, Publish) &&
		PhysicsCalls == 0 && Publishes == 0);
	return Passed;
}

bool CheckWeaponDecisionOwnership()
{
	using enum StalkerWeaponPlannerPass;
	bool Passed = Expect("the worker owns both initial and already running NPC weapon plans in fixed ticks",
		ResolveStalkerWeaponPlannerPass(true, false) == FixedTick &&
		ResolveStalkerWeaponPlannerPass(true, true) == FixedTick);
	Passed &= Expect("legacy initialization and running plans keep their distinct owners",
		ResolveStalkerWeaponPlannerPass(false, false) == Scheduler &&
		ResolveStalkerWeaponPlannerPass(false, true) == Frame);
	Passed &= Expect("only a ready, living authority that is still in the world can run a worker creature tick",
		CanRunWorkerCreatureTick(StalkerRole::Authority, true, true, false) &&
		!CanRunWorkerCreatureTick(StalkerRole::Replica, true, true, false) &&
		!CanRunWorkerCreatureTick(StalkerRole::Inactive, true, true, false) &&
		!CanRunWorkerCreatureTick(StalkerRole::Authority, false, true, false) &&
		!CanRunWorkerCreatureTick(StalkerRole::Authority, true, false, false) &&
		!CanRunWorkerCreatureTick(StalkerRole::Authority, true, true, true));
	return Passed;
}

bool CheckPerceptionSavedAges()
{
	const PerceptionClock Ordinary(800);
	const auto Fixed = PerceptionClock::Worker(800, nullptr);
	const auto Sight = Fixed.RestoreAge(250);
	const auto PreviousSight = Fixed.RestoreAge(1500);
	const auto OldHit = Fixed.RestoreAge(u32(-1));
	return Expect("perception keeps frame timestamps for scripts and restores packed ages across worker startup",
		Ordinary.Now().Time == 800 && Ordinary.RestoreAge(250).Time == 550 &&
		Ordinary.RestoreAge(1500).Time == 0 &&
		Fixed.Now().FrameTime == 800 && Sight.FrameTime == 550 && PreviousSight.FrameTime == 0 &&
		PreviousSight.Time < Sight.Time && OldHit.Time < PreviousSight.Time &&
		Fixed.SaveAge(Sight.Time) == 250 && Fixed.SaveAge(PreviousSight.Time) == 1500 &&
		Fixed.SaveAge(OldHit.Time) == u32(-1) && Fixed.Elapsed(Fixed.Now().Time + 20) == 0);
}

bool CheckWorkerPerceptionCadence()
{
	struct Observations
	{
		u64 Sight = 0;
		u64 Sound = 0;
		u64 Hit = 0;
		u64 DangerAge = 0;
		bool SoundAfterCutoff = false;
		bool operator==(const Observations&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](const std::vector<std::pair<std::chrono::milliseconds, bool>>& Frames) {
		WorkerFixedTickDriver Driver{Start};
		const auto& Authority = Driver.Authority();
		const u64 Origin = PerceptionClock::Worker(3900, &Authority).Now().Time;
		Observations Result;
		u64 Cutoff = 0;
		PerceptionStamp SoundStamp{};
		for (const auto& [Frame, Paused] : Frames)
		{
			const auto FrameTime = static_cast<u32>(3900 + Frame.count());
			const auto Advance = Driver.Advance(Start + Frame, Paused, NoOpPhase, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
				if (Tick == 2)
				{
					SoundStamp = Clock.Now();
					Result.Sound = SoundStamp.Time;
					Result.SoundAfterCutoff = Result.Sound >= Cutoff;
					Valid &= SoundStamp.FrameTime == FrameTime && Clock.Elapsed(Result.Sound) == 0;
				}
				else if (Tick == 3)
				{
					Result.DangerAge = Clock.Elapsed(Result.Sound);
					Valid &= SoundStamp.FrameTime <= FrameTime && Clock.SaveAge(Result.Sound) == Result.DangerAge;
				}
				return true;
			}, NoOpPhase, [](u64, u32) { return true; }, [&](u64 Tick) {
				if (Tick == 1)
				{
					const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
					Result.Sight = Clock.Now().Time;
					Cutoff = Result.Sight;
				}
				return true;
			}, NoOpPhase, [&](u64 Tick) {
				if (Tick == 3)
				{
					Result.Hit = PerceptionClock::Worker(FrameTime, &Authority).Now().Time;
				}
				return true;
			}, [](u64) {});
			Valid &= Advance.has_value();
			Valid &= PerceptionClock::Worker(FrameTime, &Authority).Now().Time == Origin + Driver.CompletedTick() * 20;
		}
		Driver.Stop();
		Valid &= PerceptionClock::Worker(50000, &Authority).Now().Time == Origin + Driver.CompletedTick() * 20;
		Result.Sight -= Origin;
		Result.Sound -= Origin;
		Result.Hit -= Origin;
		return Result;
	};
	const auto Partitioned = Sample({{20ms, false}, {40ms, false}, {60ms, false}});
	const auto Combined = Sample({{60ms, false}});
	const auto Paused = Sample({{20ms, false}, {5s, true}, {9s, false}, {9040ms, false}});
	return Expect("fresh sound outranks earlier sight, survives the danger cutoff and ages on simulation time",
		Valid && Partitioned == Observations{20, 40, 60, 20, true} && Combined == Partitioned && Paused == Partitioned);
}

bool CheckEnemyFrameTiming()
{
	EnemySelectionTiming Timing;
	Timing.RefreshRetention(PerceptionClock(1000));
	Timing.RecordChange(PerceptionClock(1020));
	bool Passed = Expect("frame enemy retention is exclusive and only hits after the selection change are new",
		Timing.LastSelectionTime() == 1000 && EnemyRetentionActive(PerceptionClock(3999), Timing.LastSelectionTime(), 3000) &&
		!EnemyRetentionActive(PerceptionClock(4000), Timing.LastSelectionTime(), 3000) &&
		!EnemyRetentionActive(PerceptionClock(1000), Timing.LastSelectionTime(), 0) &&
		!Timing.HasNewHit(0) && !Timing.HasNewHit(1000) && !Timing.HasNewHit(1020) && Timing.HasNewHit(1040));

	Timing.RefreshRetention(PerceptionClock(1100));
	Passed &= Expect("observing the selected enemy refreshes retention without restarting selection inertia",
		Timing.LastSelectionTime() == 1100 && EnemyRetentionActive(PerceptionClock(4021), Timing.LastSelectionTime(), 3000) &&
		!Timing.HoldSelection(PerceptionClock(4021), false, false) && Timing.HasNewHit(1040));

	Timing = {};
	Passed &= Expect("reset enemy timing uses the original zero-timestamp window",
		Timing.LastSelectionTime() == 0 && EnemyRetentionActive(PerceptionClock(2999), Timing.LastSelectionTime(), 3000) &&
		!EnemyRetentionActive(PerceptionClock(3000), Timing.LastSelectionTime(), 3000) && Timing.HasNewHit(20));
	return Passed;
}

bool CheckWorkerEnemyTiming()
{
	struct Decision
	{
		bool Retained;
		bool HoldToActor;
		bool HoldFromActor;
		bool HoldOther;
		bool operator==(const Decision&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		WorkerFixedTickDriver Driver{Start};
		const auto& Authority = Driver.Authority();
		EnemySelectionTiming Timing;
		std::vector<Decision> Decisions;
		std::chrono::milliseconds WallTime{};
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			WallTime += Delta;
			const auto Result = Driver.Advance(Start + WallTime, Paused, NoOpPhase, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(static_cast<u32>(WallTime.count()), &Authority);
				if (Tick == 1)
				{
					Timing.RecordChange(Clock);
				}
				if (Tick == 5)
				{
					Timing.RefreshRetention(Clock);
				}
				Decisions.push_back({EnemyRetentionActive(Clock, Timing.LastSelectionTime(), 3000),
					Timing.HoldSelection(Clock, true, true),
					Timing.HoldSelection(Clock, false, true),
					Timing.HoldSelection(Clock, false, false)});
				return true;
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {});
			Valid &= Result.has_value();
		};

		constexpr auto Duration = 6200ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 200ms)
			{
				const auto BeforePause = Decisions.size();
				Advance(5s, true);
				Advance(4s, false);
				const auto Clock = PerceptionClock::Worker(static_cast<u32>(WallTime.count()), &Authority);
				Valid &= Decisions.size() == BeforePause && EnemyRetentionActive(Clock, Timing.LastSelectionTime(), 3000) &&
					Timing.HoldSelection(Clock, false, false);
			}
			Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return Decisions;
	};
	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(20ms, true);
	const auto AtTick = [&](size_t Tick) -> const Decision& { return Regular[Tick - 1]; };
	return Expect("worker retention and target-switch inertia expire on the same ticks with frame partitioning and pause",
		Valid && Regular == CatchUp && Regular == Paused && Regular.size() == 310 &&
		AtTick(1).HoldToActor && !AtTick(2).HoldToActor &&
		AtTick(151).HoldOther && !AtTick(152).HoldOther &&
		AtTick(301).HoldFromActor && !AtTick(302).HoldFromActor &&
		AtTick(154).Retained && !AtTick(155).Retained);
}

bool CheckCombatActionDeadline()
{
	ActionDeadline Deadline;
	Deadline.Start(1000, std::nullopt);
	bool Passed = Expect("legacy action deadlines and start stamps use frame time",
		Deadline.StartFrameTime() == 1000 && Deadline.StartedThisTurn(1000, std::nullopt) &&
		!Deadline.StartedThisTurn(1001, std::nullopt) && Deadline.Reached(1000, std::nullopt, 0) &&
		!Deadline.Reached(1019, std::nullopt, 20) && Deadline.Reached(1020, std::nullopt, 20));

	constexpr u64 StartTime = (u64{1} << 34) + 20;
	Deadline.Start(1200, StartTime);
	Passed &= Expect("combat action completion reads current inertia against the original simulation start",
		Deadline.StartFrameTime() == 1200 && Deadline.StartedThisTurn(1300, StartTime) &&
		!Deadline.StartedThisTurn(1200, StartTime + 20) &&
		!Deadline.Reached(9000, StartTime + 40, 41) && Deadline.Reached(1200, StartTime + 40, 40) &&
		!Deadline.Reached(9000, std::nullopt, 40) && !Deadline.Reached(9000, StartTime - 20, 0));

	Deadline.Start(1230, StartTime + 40);
	Passed &= Expect("reinitializing a combat action restarts its deadline",
		!Deadline.Reached(1230, StartTime + 40, 20) && Deadline.Reached(1230, StartTime + 60, 20));

	Deadline.Start(1400, std::nullopt);
	Passed &= Expect("reusing an action with a frame clock clears its previous simulation deadline",
		!Deadline.Reached(1419, StartTime + 100, 20) && Deadline.Reached(1420, std::nullopt, 20) &&
		Deadline.StartedThisTurn(1400, std::nullopt));
	return Passed;
}

bool CheckWorkerCombatPlannerTiming()
{
	struct CompletionTicks
	{
		u64 Action = 0;
		u64 LookOut = 0;
		u64 PersonalThrow = 0;
		u64 SquadThrow = 0;
		bool operator==(const CompletionTicks&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		WorkerFixedTickDriver Driver{Start};
		const auto& Authority = Driver.Authority();
		ActionDeadline Action;
		CompletionTicks Ticks;
		u64 LastPostureChange = 0;
		u64 LastPersonalThrow = 0;
		u64 LastSquadThrow = 0;
		std::chrono::milliseconds WallTime{};
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			WallTime += Delta;
			const u32 FrameTime = static_cast<u32>(WallTime.count());
			const auto Result = Driver.Advance(Start + WallTime, Paused, NoOpPhase, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
				if (Tick == 1)
				{
					Action.Start(FrameTime, Clock.SimulationTime());
					LastPersonalThrow = LastSquadThrow = Clock.Now().Time;
				}
				if (Tick == 2)
				{
					LastSquadThrow = Clock.Now().Time;
				}
				if (!Ticks.Action && Action.Reached(FrameTime, Clock.SimulationTime(), 41))
				{
					Ticks.Action = Tick;
				}
				if (!Ticks.LookOut && LookOutPostureChangeDue(Clock, LastPostureChange))
				{
					Ticks.LookOut = Tick;
					LastPostureChange = Clock.Now().Time;
					Valid &= !LookOutPostureChangeDue(Clock, LastPostureChange);
				}
				if (!Ticks.PersonalThrow && GrenadeCooldownElapsed(Clock, LastPersonalThrow, 60))
				{
					Ticks.PersonalThrow = Tick;
				}
				if (!Ticks.SquadThrow && GrenadeCooldownElapsed(Clock, LastSquadThrow, 20))
				{
					Ticks.SquadThrow = Tick;
				}
				Valid &= Action.StartedThisTurn(FrameTime, Clock.SimulationTime()) == (Tick == 1);
				return true;
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {});
			Valid &= Result.has_value();
		};

		constexpr auto Duration = 5040ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 20ms)
			{
				Advance(5s, true);
				Advance(4s, false);
				const auto Clock = PerceptionClock::Worker(static_cast<u32>(WallTime.count()), &Authority);
				Valid &= !Action.Reached(Clock.Now().FrameTime, Clock.SimulationTime(), 41) &&
					!LookOutPostureChangeDue(Clock, LastPostureChange) &&
					!GrenadeCooldownElapsed(Clock, LastPersonalThrow, 60);
			}
			Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return Ticks;
	};
	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(20ms, true);
	const bool Cadence = Expect("combat action, look-out and grenade deadlines keep their tick across catch-up and pause",
		Valid && Regular == CompletionTicks{4, 250, 5, 4} && CatchUp == Regular && Paused == Regular);
	const auto StartingWorker = PerceptionClock::Worker(9000, nullptr);
	const bool Startup = Expect("combat cooldowns use the worker tick origin before the first tick",
		StartingWorker.SimulationTime() == StartingWorker.Now().Time &&
		!LookOutPostureChangeDue(StartingWorker, 0) && !GrenadeCooldownElapsed(StartingWorker, 0, 0) &&
		!PerceptionClock(9000).SimulationTime() && LookOutPostureChangeDue(PerceptionClock(9000), 0) &&
		GrenadeCooldownElapsed(PerceptionClock(9000), 0, 0));
	return Cadence && Startup;
}

bool CheckHearingDecay()
{
	const float SameTick = DecayHearingThreshold(0.8f, 0.1f, 0.5f, 0.5f, 20, 0);
	const float AfterTick = DecayHearingThreshold(0.8f, 0.1f, 0.5f, 0.5f, 20, 20);
	const float Floor = DecayHearingThreshold(0.8f, 0.1f, 0.5f, 0.5f, 20, 200);
	return Expect("hearing applies the per-sound multiplier at zero elapsed time and decays to the configured floor",
		SameTick == 0.4f && AfterTick > 0.199f && AfterTick < 0.201f && Floor == 0.1f);
}

bool CheckSoundDispatchOwnership()
{
	using enum SoundEventDispatchPass;
	return Expect("ordinary levels dispatch on the frame and workers dispatch on fixed ticks once the level is ready",
		CanDispatchSoundEvents(true, false, Frame) && !CanDispatchSoundEvents(true, false, FixedTick) &&
		!CanDispatchSoundEvents(true, true, Frame) && CanDispatchSoundEvents(true, true, FixedTick) &&
		!CanDispatchSoundEvents(false, false, Frame) && !CanDispatchSoundEvents(false, false, FixedTick) &&
		!CanDispatchSoundEvents(false, true, Frame) && !CanDispatchSoundEvents(false, true, FixedTick));
}

struct SoundPulse
{
	u64 Source;
	float Range;

	bool operator==(const SoundPulse&) const = default;
};

bool CheckSoundPulseRegistration()
{
	using enum SoundEventDispatchPass;
	SoundEventQueue<std::vector<SoundPulse>> Pulses;
	std::vector<SoundPulse> Registered;
	u32 RegistrationPasses = 0;
	const auto Register = [&](const std::vector<SoundPulse>& Batch) {
		++RegistrationPasses;
		Registered.insert(Registered.end(), Batch.begin(), Batch.end());
	};

	Pulses.Push({1, 21.f});
	Pulses.Drain(FixedTick, Register);
	bool Passed = Expect("ordinary sound pulses wait for the audio frame", RegistrationPasses == 0 && Registered.empty());
	Pulses.Drain(Frame, Register);
	Passed &= Expect("the ordinary audio frame registers pulses", RegistrationPasses == 1 && Registered == std::vector<SoundPulse>{{1, 21.f}});

	Registered.clear();
	Pulses.Reset(FixedTick);
	Pulses.Push({3, 30.f});
	Pulses.Push({4, 45.f});
	Pulses.Push({3, 31.f});
	Pulses.Drain(Frame, Register);
	Pulses.Push({4, 46.f});
	Pulses.Drain(Frame, Register);
	Passed &= Expect("worker audio frames leave pending pulses for the tick", RegistrationPasses == 1 && Registered.empty());
	Registered.clear();
	Pulses.CancelSource(3);
	Pulses.Push({3, 36.f});
	Pulses.Drain(FixedTick, Register);
	Pulses.Drain(FixedTick, Register);
	Passed &= Expect("cancellation removes every old pulse for a source and the tick consumes the remaining pulses once",
		Registered == std::vector<SoundPulse>{{4, 45.f}, {4, 46.f}, {3, 36.f}});

	Registered.clear();
	Pulses.Push({3, 12.f});
	Pulses.Reset(FixedTick);
	Pulses.Drain(FixedTick, Register);
	Passed &= Expect("replacing a worker handler discards pending pulses even when the pass stays the same", Registered.empty());
	Registered.clear();
	Pulses.Push({3, 18.f});
	Pulses.Reset(Frame);
	Pulses.Push({5, 23.f});
	Pulses.Drain(FixedTick, Register);
	Pulses.Drain(Frame, Register);
	Passed &= Expect("changing the sound handler discards old pulses and restores frame ownership", Registered == std::vector<SoundPulse>{{5, 23.f}});
	return Passed;
}

class WorkerDecisionsFixture
{
public:
	WorkerDecisionsFixture()
	{
		AudioPulses.Reset(SoundEventDispatchPass::FixedTick);
	}

	void RegisterSounds(SoundEventDispatchPass Pass)
	{
		AudioPulses.Drain(Pass, [this](const std::vector<SoundPulse>& Batch) {
			for (const SoundPulse& Pulse : Batch)
			{
				PendingSounds.push_back(Pulse.Source);
			}
		});
	}

	void DispatchSounds(SoundEventDispatchPass Pass)
	{
		if (CanDispatchSoundEvents(true, true, Pass))
		{
			HeardSounds.insert(HeardSounds.end(), PendingSounds.begin(), PendingSounds.end());
			PendingSounds.clear();
		}
	}

	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused = false)
	{
		return Driver.Advance(Now, Paused, [this](u64 Tick) {
			Visits.push_back({Tick, 0});
			return Tick != FailBoundaryAt;
		}, [this](u64 Tick) {
			return RunWorkerStalkerDecisions([&] {
				ExpiryTicks.push_back(Tick);
			}, [&] {
				const auto Phase = Driver.Authority().ActiveTickPhase();
				Ordered &= Phase == TickPhaseContext{TickPhase::Decisions, Tick} &&
					!ExpiryTicks.empty() && ExpiryTicks.back() == Tick;
				Visits.push_back({Tick, 1});
				RegisterSounds(SoundEventDispatchPass::FixedTick);
			}, [&] {
				const auto Phase = Driver.Authority().ActiveTickPhase();
				Ordered &= Phase == TickPhaseContext{TickPhase::Decisions, Tick};
				Visits.push_back({Tick, 2});
				DispatchSounds(SoundEventDispatchPass::FixedTick);
			}, [&] {
				Visits.push_back({Tick, 3});
				SchedulerSounds.push_back(HeardSounds);
				HeardSounds.clear();
				ScheduledGoal = Tick;
				return Tick != FailSchedulerAt;
			}, [&] {
				DistributionTicks.push_back(Tick);
			}, [&] {
				const auto Phase = Driver.Authority().ActiveTickPhase();
				Ordered &= Phase == TickPhaseContext{TickPhase::Decisions, Tick} && ScheduledGoal == Tick;
				Visits.push_back({Tick, 4});
				WeaponGoal = ScheduledGoal;
			});
		}, [this](u64 Tick) {
			PreparedGoals.push_back(WeaponGoal);
			Visits.push_back({Tick, 5});
			return true;
		}, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [this](u64 Tick) {
			Ordered &= Driver.CompletedTick() == Tick;
			Visits.push_back({Tick, 6});
		});
	}

	WorkerFixedTickDriver Driver{Start};
	std::vector<TickVisit> Visits;
	std::vector<u64> PreparedGoals;
	SoundEventQueue<std::vector<SoundPulse>> AudioPulses;
	std::vector<u64> PendingSounds;
	std::vector<u64> ExpiryTicks;
	std::vector<u64> DistributionTicks;
	std::vector<std::vector<u64>> SchedulerSounds;
	u64 FailBoundaryAt = 0;
	u64 FailSchedulerAt = 0;
	bool Ordered = true;

private:
	std::vector<u64> HeardSounds;
	u64 ScheduledGoal = 0;
	u64 WeaponGoal = 0;
};

bool CheckWorkerSquadDistributionOrder()
{
	struct SquadTick
	{
		u64 Tick;
		u16 Assignment;
		bool operator==(const SquadTick&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::initializer_list<std::pair<std::chrono::milliseconds, bool>> Frames, bool Reverse) {
		WorkerFixedTickDriver Driver{Start};
		std::vector<SquadTick> Planned;
		std::vector<u64> Distributed;
		WorkerSquadEnemyDistribution Distribution;
		u16 CurrentAssignment = 0;
		for (const auto& [Now, Paused] : Frames)
		{
			Valid &= Driver.Advance(Start + Now, Paused, NoOpPhase, [&](u64 Tick) {
				const auto Members = Reverse ? std::array<u16, 2>{2, 1} : std::array<u16, 2>{1, 2};
				u16 LatestSeen = 0;
				u16 Applied = 0;
				return RunWorkerStalkerDecisions([] {}, [] {}, [] {}, [&] {
					LatestSeen = static_cast<u16>(40 + Tick);
					return true;
				}, [&] {
					const auto Phase = Driver.Authority().ActiveTickPhase();
					const auto VisitDueStalkers = [&](const auto& Visit) {
						for (const u16 Member : Members)
						{
							Visit(Member);
						}
					};
					u16 Selected = 0;
					RunWorkerSquadEnemySelection(VisitDueStalkers, [&](u16 Member) {
						++Selected;
						if ((Member == 1 && Tick == 1) || (Member == 2 && Tick <= 2))
						{
							Distribution.Request();
						}
					}, [&](u16) {
						Valid &= Selected == Members.size() && Applied == 0;
						if (Distribution.TryBegin(Phase))
						{
							Distributed.push_back(Tick);
							CurrentAssignment = LatestSeen;
							Valid &= Distribution.PublishedOn(Tick);
						}
					}, [&](u16) {
						Valid &= CurrentAssignment == (Tick == 1 ? 41 : 42);
						++Applied;
					});
				}, [&] {
					Valid &= Applied == Members.size();
					Planned.push_back({Tick, CurrentAssignment});
				});
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {}).has_value();
		}
		Valid &= Distributed == std::vector<u64>{1, 2};
		return Planned;
	};
	const std::vector<SquadTick> Expected{{1, 41}, {2, 42}, {3, 42}};
	const auto Regular = Sample({{20ms, false}, {40ms, false}, {60ms, false}}, false);
	const auto CatchUp = Sample({{60ms, false}}, true);
	const auto Paused = Sample({{20ms, false}, {5s, true}, {9s, false}, {9040ms, false}}, true);
	return Expect("worker squads publish one post-perception assignment for periodic and fallback requests before planning",
		Valid && Regular == Expected && CatchUp == Expected && Paused == Expected);
}

bool CheckWorkerSquadDistributionGate()
{
	WorkerSquadEnemyDistribution Requested;
	WorkerSquadEnemyDistribution Idle;
	Requested.Request();
	bool Passed = Expect("worker squads defer distribution to Decisions",
		!Requested.TryBegin(std::nullopt) && !Requested.TryBegin(TickPhaseContext{TickPhase::Prepare, 1}));
	const TickPhaseContext First{TickPhase::Decisions, 1};
	const TickPhaseContext Next{TickPhase::Decisions, 2};
	Passed &= Expect("a request is isolated to its squad and publishes on its current tick",
		Requested.TryBegin(First) && Requested.PublishedOn(1) && !Idle.TryBegin(First) && !Idle.PublishedOn(1));
	Requested.Request();
	Passed &= Expect("a request after distribution waits for the next tick",
		!Requested.TryBegin(First) && Requested.TryBegin(Next) && Requested.PublishedOn(2) &&
		!Requested.TryBegin(TickPhaseContext{TickPhase::Decisions, 3}));
	return Passed;
}

bool CheckWorkerStalkerPlanningElapsed()
{
	struct Turn
	{
		u64 Tick;
		std::optional<u32> Elapsed;
		bool operator==(const Turn&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::initializer_list<std::pair<std::chrono::milliseconds, bool>> Frames) {
		WorkerFixedTickDriver Driver{Start};
		const auto& Authority = Driver.Authority();
		WorkerStalkerPlanningClock Planning;
		std::vector<Turn> Turns;
		for (const auto& [Now, Paused] : Frames)
		{
			const auto FrameTime = static_cast<u32>(5000 + Now.count());
			Valid &= Driver.Advance(Start + Now, Paused, NoOpPhase, [&](u64 Tick) {
				return RunWorkerStalkerDecisions([] {}, [] {}, [] {}, [] { return true; }, [] {}, [&] {
					if (Tick != 2)
					{
						const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
						Turns.push_back({Tick, Planning.TryBegin(Authority, Clock)});
					}
				});
			}, NoOpPhase, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {}).has_value();
		}
		return Turns;
	};

	const std::vector<Turn> Expected{{1, 20}, {3, 40}, {4, 20}};
	const auto Regular = Sample({{20ms, false}, {40ms, false}, {60ms, false}, {80ms, false}});
	const auto CatchUp = Sample({{80ms, false}});
	const auto Paused = Sample({{40ms, false}, {5s, true}, {9s, false}, {9040ms, false}});
	return Expect("worker planning starts with one tick and measures the time between due turns through catch-up and pauses",
		Valid && Regular == Expected && CatchUp == Expected && Paused == Expected);
}

bool CheckWorkerStalkerPlanningTurnGate()
{
	WorkerFixedTickDriver Driver{Start};
	const auto& Authority = Driver.Authority();
	WorkerStalkerPlanningClock Planning;
	WorkerStalkerPlanningClock NewlyReady;
	bool PhaseBound = !Planning.TryBegin(Authority, PerceptionClock::Worker(5000, &Authority));
	bool OncePerTurn = true;
	bool NewLife = true;
	bool Advanced = true;
	std::vector<std::optional<u32>> NativeTurns;
	for (u64 Index = 1; Index <= 5; ++Index)
	{
		const auto FrameTime = static_cast<u32>(5000 + Index * 100);
		Advanced &= Driver.Advance(Start + std::chrono::milliseconds(Index * 20), false, NoOpPhase, [&](u64 Tick) {
			const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
			PhaseBound &= !Planning.TryBegin(Authority, PerceptionClock(FrameTime));
			if (Tick == 5)
			{
				Planning = {};
			}
			if (Tick != 3)
			{
				const auto Elapsed = Planning.TryBegin(Authority, Clock);
				if (Tick != 2)
				{
					NativeTurns.push_back(Elapsed);
				}
				OncePerTurn &= !Planning.TryBegin(Authority, Clock);
			}
			if (Tick == 4)
			{
				NewLife &= NewlyReady.TryBegin(Authority, Clock) == 20;
			}
			return true;
		}, [&](u64) {
			PhaseBound &= !Planning.TryBegin(Authority, PerceptionClock::Worker(FrameTime, &Authority));
			return true;
		}, [](u64, u32) { return true; }, NoOpPhase, NoOpPhase, NoOpPhase, [](u64) {}).has_value();
	}

	bool Passed = Expect("worker elapsed time is available only in the simulation Decisions phase", Advanced && PhaseBound);
	Passed &= Expect("a duplicate planning visit cannot spend elapsed time twice", OncePerTurn);
	Passed &= Expect("a script-controlled turn advances the baseline and a new life starts with one tick",
		NewLife && NativeTurns == std::vector<std::optional<u32>>{20, 40, 20});
	return Passed;
}

bool CheckWorkerWeaponDecisions()
{
	WorkerDecisionsFixture Combined;
	WorkerDecisionsFixture Partitioned;
	const std::vector<u64> QueuedSounds{41, 43};
	for (u64 Source : QueuedSounds)
	{
		Combined.AudioPulses.Push({Source, 10.f});
		Partitioned.AudioPulses.Push({Source, 10.f});
	}
	Combined.RegisterSounds(SoundEventDispatchPass::Frame);
	Combined.DispatchSounds(SoundEventDispatchPass::Frame);
	bool Idle = Combined.PendingSounds.empty() && Combined.Advance(Start + 19ms).has_value() &&
		Combined.Advance(Start + 1s, true).has_value();
	Combined.RegisterSounds(SoundEventDispatchPass::Frame);
	Combined.DispatchSounds(SoundEventDispatchPass::Frame);
	Idle &= Combined.Advance(Start + 2s).has_value() && Combined.PendingSounds.empty() && Combined.Visits.empty();
	const auto CatchUp = Combined.Advance(Start + 2060ms);
	bool Stepped = true;
	for (u64 Tick = 1; Tick <= 3; ++Tick)
	{
		Stepped &= Partitioned.Advance(Start + 20ms * Tick).has_value();
	}
	const std::vector<TickVisit> Expected{
		{1, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6},
		{2, 0}, {2, 1}, {2, 2}, {2, 3}, {2, 4}, {2, 5}, {2, 6},
		{3, 0}, {3, 1}, {3, 2}, {3, 3}, {3, 4}, {3, 5}, {3, 6}};
	const bool DecisionsOrdered = Expect("every due tick registers and dispatches sound before scheduling and weapon decisions",
		Idle && Stepped && CatchUp == FixedStepClock::Update{3, 3} && Combined.Ordered && Partitioned.Ordered &&
		Combined.Visits == Expected && Partitioned.Visits == Expected && Combined.PreparedGoals == std::vector<u64>{1, 2, 3} &&
		Partitioned.PreparedGoals == Combined.PreparedGoals);
	const bool SoundsDelivered = Expect("the scheduler sees queued notifications in order on the first due tick across frame partitions",
		Combined.SchedulerSounds == std::vector<std::vector<u64>>{QueuedSounds, {}, {}} &&
		Partitioned.SchedulerSounds == Combined.SchedulerSounds && Combined.PendingSounds.empty() && Partitioned.PendingSounds.empty());
	return DecisionsOrdered && SoundsDelivered;
}

bool CheckSoundDispatchAfterBoundaryFailure()
{
	WorkerDecisionsFixture Host;
	Host.AudioPulses.Push({41, 10.f});
	Host.FailBoundaryAt = 1;
	return Expect("a failed boundary prevents sound registration, dispatch and scheduling",
		!Host.Advance(Start + 20ms) && !Host.Driver.IsReady() && Host.Driver.CompletedTick() == 0 &&
		Host.Visits == std::vector<TickVisit>{{1, 0}} && Host.ExpiryTicks.empty() && Host.DistributionTicks.empty() &&
		Host.PendingSounds.empty() && Host.SchedulerSounds.empty());
}

bool CheckWeaponDecisionsAfterSchedulerFailure()
{
	WorkerDecisionsFixture Host;
	Host.FailSchedulerAt = 2;
	const bool FirstCommitted = Host.Advance(Start + 20ms) == FixedStepClock::Update{1, 1};
	Host.AudioPulses.Push({41, 10.f});
	return Expect("scheduler failure follows sound registration and dispatch and prevents NPC decisions and publication",
		FirstCommitted && !Host.Advance(Start + 60ms) && !Host.Driver.IsReady() && Host.Driver.CompletedTick() == 1 &&
		!Host.Advance(Start + 80ms) &&
		Host.Visits == std::vector<TickVisit>{{1, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6}, {2, 0}, {2, 1}, {2, 2}, {2, 3}} &&
		Host.PreparedGoals == std::vector<u64>{1} && Host.PendingSounds.empty() &&
		Host.SchedulerSounds == std::vector<std::vector<u64>>{{}, {41}} &&
		Host.ExpiryTicks == std::vector<u64>{1, 2} && Host.DistributionTicks == std::vector<u64>{1});
}
}

bool Run()
{
	const bool WeatherCycle = CheckWeatherCycleChanges();
	const bool WeatherEffects = CheckWeatherEffectDeadlines();
	const bool WeatherTrackEdges = CheckWeatherTrackEdges();
	const bool WeatherAtmosphere = CheckWeatherAtmosphere();
	const bool WeatherBoundary = CheckWeatherRejectedBoundary();
	const bool WeatherCadence = CheckWeatherFixedTickCadence();
	const bool ClockCadence = CheckWorkerClockCadence();
	const bool GameClockChanges = CheckWorkerGameClockFactorChanges();
	const bool EnvironmentClockChanges = CheckWorkerEnvironmentClockChanges();
	const bool GameClockBoundary = CheckWorkerGameClockFailedBoundary();
	const bool GameClockLimits = CheckWorkerGameClockLimits();
	const bool Handoff = CheckSchedulerHandoff();
	const bool Cadence = CheckWorkerCadence();
	const bool Paused = CheckPauseAndFailure();
	const bool Ownership = CheckWeaponDecisionOwnership();
	const bool Decisions = CheckWorkerWeaponDecisions();
	const bool SquadDistribution = CheckWorkerSquadDistributionOrder();
	const bool SquadDistributionGate = CheckWorkerSquadDistributionGate();
	const bool PlanningElapsed = CheckWorkerStalkerPlanningElapsed();
	const bool PlanningTurnGate = CheckWorkerStalkerPlanningTurnGate();
	const bool SchedulerFailure = CheckWeaponDecisionsAfterSchedulerFailure();
	const bool PerceptionCadence = CheckWorkerPerceptionCadence();
	const bool PerceptionAges = CheckPerceptionSavedAges();
	const bool EnemyFrames = CheckEnemyFrameTiming();
	const bool EnemyTicks = CheckWorkerEnemyTiming();
	const bool ActionDeadline = CheckCombatActionDeadline();
	const bool CombatPlanner = CheckWorkerCombatPlannerTiming();
	const bool DangerRefresh = CheckDangerLocationRefresh();
	const bool DangerCadence = CheckWorkerDangerLocationCadence();
	const bool FrameGrenades = CheckFrameSquadGrenadeTiming();
	const bool WorkerGrenades = CheckWorkerSquadGrenadeTiming();
	const bool WorkerAlarmEdges = CheckWorkerGrenadeAlarmEdges();
	const bool WrappedTime = CheckWrappedPerceptionTime();
	const bool FrameDeathReaction = CheckFrameSquadDeathReaction();
	const bool WorkerDeathReaction = CheckWorkerSquadDeathReaction();
	const bool Hearing = CheckHearingDecay();
	const bool SoundOwnership = CheckSoundDispatchOwnership();
	const bool SoundRegistration = CheckSoundPulseRegistration();
	const bool BoundaryFailure = CheckSoundDispatchAfterBoundaryFailure();
	return CheckExclusiveExecution() && ClockCadence && GameClockChanges && GameClockBoundary && GameClockLimits &&
		EnvironmentClockChanges && WeatherCycle && WeatherEffects && WeatherTrackEdges && WeatherAtmosphere &&
		WeatherBoundary && WeatherCadence &&
		Paused && Handoff && Cadence && Ownership && SoundOwnership && Decisions &&
		SoundRegistration && BoundaryFailure && SchedulerFailure && PerceptionCadence && PerceptionAges && Hearing &&
		EnemyFrames && EnemyTicks && ActionDeadline && CombatPlanner && DangerRefresh && DangerCadence &&
		FrameGrenades && WorkerGrenades && WorkerAlarmEdges && WrappedTime && FrameDeathReaction && WorkerDeathReaction && SquadDistribution && SquadDistributionGate && PlanningElapsed && PlanningTurnGate;
}
}

