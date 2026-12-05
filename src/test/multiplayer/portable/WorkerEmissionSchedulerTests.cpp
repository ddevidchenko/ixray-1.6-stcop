#include "../../../xrEngine/WorkerWeatherTimeline.h"
#include "../../../xrGame/Multiplayer/WorkerBoundary.h"
#include "../../../xrGame/Multiplayer/WorkerEmissionScheduler.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerGameClock.h"

#include <cstdio>
#include <string_view>
#include <tuple>
#include <vector>

namespace WorkerEmissionSchedulerTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;
using Phase = WorkerEmissionPhase;
static_assert(std::string_view(WorkerEmissionPhaseName(Phase::Idle)) == "idle");
static_assert(std::string_view(WorkerEmissionPhaseName(Phase::Warning)) == "warning");
static_assert(std::string_view(WorkerEmissionPhaseName(Phase::Impact)) == "impact");
static_assert(std::string_view(WorkerEmissionPhaseName(Phase::Recovery)) == "recovery");
constexpr WorkerEmissionPhaseDurations ShortPhases{1, 1, 1};

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOpPhase = [](u64)
{ return true; };
using WeatherTrack = WorkerWeather::Track<int, int>;
using WeatherTimeline = WorkerWeather::Timeline<int, int>;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckSchedule()
{
	constexpr WorkerEmissionInterval Initial{2, 2};
	constexpr WorkerEmissionInterval Repeat{3, 3};
	auto Scheduler = WorkerEmissionScheduler::Start(10000, Initial, Repeat, ShortPhases, 1).value();
	std::vector<u64> Requests;
	u64 Tick = 0;
	const auto Advance = [&](u64 GameTime, u64 Weather, u64 Result = 0)
	{
		Scheduler.Advance(++Tick, GameTime, Weather, [&]
						  {
			Requests.push_back(GameTime);
			return Result; });
	};

	Advance(11000, 0);
	Advance(1000, 0);
	Advance(1999, 0);
	Advance(2000, 10);
	Advance(15000, 10);
	bool Passed = Expect("rewinding preserves the countdown and busy weather holds one due emission", Requests.empty());
	Advance(15000, 0);
	Advance(15000, 0, 11);
	Advance(20000, 11);
	Passed &= Expect("a rejected start retries and an accepted effect owns the active interval", Requests == std::vector<u64>{15000, 15000});

	Advance(21000, 12);
	Advance(22000, 12);
	Advance(24999, 0);
	Advance(25000, 0, 13);
	Passed &= Expect("the cooldown starts once recovery and the worker's own playback end", Requests == std::vector<u64>{15000, 15000, 25000});

	Advance(26000, 0);
	Advance(27000, 0);
	Advance(28000, 0);
	Advance(10000000, 0, 14);
	Passed &= Expect("a large forward jump starts one emission without replaying missed intervals", Requests == std::vector<u64>{15000, 15000, 25000, 10000000});

	Passed &= Expect("delay ranges must be positive and ordered", !WorkerEmissionScheduler::Start(0, {0, 2}, Repeat, ShortPhases, 1) && !WorkerEmissionScheduler::Start(0, Initial, {3, 2}, ShortPhases, 1));
	return Passed;
}

bool CheckClockRewind()
{
	auto Scheduler = WorkerEmissionScheduler::Start(10000, {2, 2}, {3, 3}, ShortPhases, 1).value();
	std::vector<u64> Requests;
	u64 Tick = 0;
	const auto Advance = [&](u64 At)
	{
		Scheduler.Advance(++Tick, At, 0, [&]
						  {
			Requests.push_back(At);
			return u64{1}; });
	};
	Advance(10500);
	Advance(100);
	Advance(1599);
	const bool Early = !Requests.empty();
	Advance(1600);
	return Expect("a game clock rewind keeps the exact remaining delay", !Early && Requests == std::vector<u64>{1600});
}

bool CheckPhaseDeadlines()
{
	auto Scheduler = WorkerEmissionScheduler::Start(0, {1, 1}, {2, 2}, {2, 3, 2}, 1).value();
	u32 Attempts = 0;
	const auto Advance = [&](u64 Tick, u64 At, u64 Playing, u64 Admission = 0)
	{
		Scheduler.Advance(Tick, At, Playing, [&]
						  {
			++Attempts;
			return Admission; });
		return Scheduler.Phase();
	};

	const auto Initial = Scheduler.Phase();
	const auto Early = Advance(1, 999, 0);
	const auto Busy = Advance(2, 1000, 5);
	const auto Refused = Advance(3, 1000, 0);
	const auto RepeatedRefusal = Advance(3, 1000, 0, 9);
	bool Passed = Expect("busy or refused playback stays idle and a duplicate tick cannot retry the admission", Initial == Phase::Idle && Early == Phase::Idle && Busy == Phase::Idle && Refused == Phase::Idle && RepeatedRefusal == Phase::Idle && Attempts == 1);

	const auto Began = Advance(4, 1000, 0, 6);
	const auto RepeatedStart = Advance(4, 9000000, 0);
	Passed &= Expect("warning begins on the accepted tick and a duplicate tick cannot progress it", Began == Phase::Warning && RepeatedStart == Phase::Warning && Attempts == 2);

	const auto BeforeImpact = Advance(5, 0, 7);
	const auto Impact = Advance(6, 0, 7);
	const auto StaleTick = Advance(5, 0, 7);
	Passed &= Expect("impact starts after the exact warning duration even when playback is replaced", BeforeImpact == Phase::Warning && Impact == Phase::Impact && StaleTick == Phase::Impact);

	const auto BeforeRecovery = Advance(8, 9999999, 0);
	const auto Recovery = Advance(9, 1, 0);
	const auto BeforeEnd = Advance(10, 1, 0);
	const auto End = Advance(11, 1, 0);
	Passed &= Expect("impact and recovery use fixed tick windows through calendar jumps and a frozen game clock", BeforeRecovery == Phase::Impact && Recovery == Phase::Recovery && BeforeEnd == Phase::Recovery && End == Phase::Idle);

	const auto BeforeNext = Advance(12, 2000, 0);
	const auto Next = Advance(13, 2001, 0, 8);
	Passed &= Expect("recovery completion arms one new game-time countdown", BeforeNext == Phase::Idle && Next == Phase::Warning && Attempts == 3);
	return Passed;
}

bool CheckWeatherTail()
{
	auto Scheduler = WorkerEmissionScheduler::Start(0, {1, 1}, {2, 2}, ShortPhases, 1).value();
	u32 Starts = 0;
	const auto Advance = [&](u64 Tick, u64 At, u64 Playing)
	{
		Scheduler.Advance(Tick, At, Playing, [&]
						  { return u64{++Starts}; });
		return Scheduler.Phase();
	};

	bool Passed = Expect("the gameplay phases end on schedule even while their weather lingers", Advance(1, 1000, 0) == Phase::Warning && Advance(2, 1100, 1) == Phase::Impact && Advance(3, 1200, 1) == Phase::Recovery && Advance(4, 1300, 1) == Phase::Idle && Advance(5, 20000, 1) == Phase::Idle && Starts == 1);
	Passed &= Expect("the lingering effect keeps cooldown unarmed until its slot is released", Advance(6, 30000, 2) == Phase::Idle && Advance(7, 31999, 0) == Phase::Idle && Advance(8, 32000, 0) == Phase::Warning && Starts == 2);
	return Passed;
}

bool CheckPlaybackIdentity()
{
	auto Weather = WeatherTimeline::Start(0, WeatherTrack{1, {{0, 1}}}).value();
	const WeatherTrack Emission{2, {{40, 2}}};
	bool Passed = Weather.ActiveEffectId() == 0 && Weather.StartEffect(Emission, 0);
	const u64 First = Weather.ActiveEffectId();
	Passed &= First != 0 && !Weather.StartEffect(Emission, 0) && Weather.ActiveEffectId() == First;
	Weather.Advance(40);
	Passed &= Weather.ActiveEffectId() == 0 && Weather.StartEffect(Emission, 0);
	Passed &= Weather.ActiveEffectId() != 0 && Weather.ActiveEffectId() != First;
	Passed &= Weather.SetCycle(WeatherTrack{3, {{0, 3}}}, true);
	return Expect("weather identifies successful playbacks independently of name, refusal, expiry and cancellation", Passed && Weather.ActiveEffectId() == 0);
}

bool CheckBoundarySchedule()
{
	using Visit = std::tuple<u64, int, Phase>;
	const auto Run = [](bool CatchUp, bool Pause)
	{
		bool Valid = true;
		WorkerFixedTickDriver Driver(Start);
		WorkerMapClocks Clocks(0, 50.f, 0, 1.f);
		auto Weather = WeatherTimeline::Start(0, WeatherTrack{1, {{0, 1}}}).value();
		auto Scheduler = WorkerEmissionScheduler::Start(0, {2, 2}, {2, 2}, ShortPhases, 1).value();
		std::vector<Visit> Visits;
		auto Wall = 0ms;
		u64 WeatherTick = 0;
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused)
		{
			Wall += Delta;
			const auto Boundary = [&](u64 Tick)
			{
				const auto ApplyWorld = [&]
				{ return Tick != 8; };
				const auto AdvanceClocks = [&]
				{ Clocks.Advance(Tick); };
				const auto SampleWeather = [&]
				{ Weather.Advance(Clocks.Environment().Time()); };
				const auto UpdateWeather = [&]
				{ WeatherTick = Tick; };
				const auto UpdateEmission = [&]
				{
					Valid &= WeatherTick == Tick;
					Scheduler.Advance(Tick, Clocks.Game().Time(), Weather.ActiveEffectId(), [&]
									  {
						Valid &= Weather.StartEffect(WeatherTrack{2, {{40, 2}}}, 0);
						return Weather.ActiveEffectId(); });
					return true;
				};
				return RunWorkerBoundary(ApplyWorld, AdvanceClocks, SampleWeather, UpdateWeather, UpdateEmission);
			};
			const auto Decide = [&](u64 Tick)
			{
				Visits.emplace_back(Tick, Weather.Read().Name, Scheduler.Phase());
				return true;
			};
			return Driver.Advance(Start + Wall, Paused, Boundary, Decide, NoOpPhase, [](u64, u32)
								  { return true; },
								  NoOpPhase,
								  NoOpPhase,
								  NoOpPhase,
								  [](u64) {})
				.has_value();
		};
		Valid &= Advance(20ms, false);
		if (Pause)
		{
			Valid &= Advance(500ms, true) && Advance(200ms, false);
			Valid &= Visits == std::vector<Visit>{{1, 1, Phase::Idle}};
		}
		for (auto Elapsed = 0ms; Elapsed < 120ms;)
		{
			const auto Interval = CatchUp ? 60ms : 20ms;
			Valid &= Advance(Interval, false);
			Elapsed += Interval;
		}
		Valid &= !Advance(20ms, false) && WeatherTick == 7 && Clocks.Game().Time() == 7000 && Weather.Read().Name == 2 && Scheduler.Phase() == Phase::Warning;
		return Valid && Visits == std::vector<Visit>{
									  {1, 1, Phase::Idle}, {2, 2, Phase::Warning}, {3, 2, Phase::Impact}, {4, 1, Phase::Recovery}, {5, 1, Phase::Idle}, {6, 1, Phase::Idle}, {7, 2, Phase::Warning}
								  };
	};
	return Expect("emissions run after weather and before decisions with catch-up, pauses and a rejected boundary", Run(false, false) && Run(true, false) && Run(true, true));
}
} // namespace

bool Run()
{
	bool Passed = CheckSchedule();
	Passed &= CheckClockRewind();
	Passed &= CheckPhaseDeadlines();
	Passed &= CheckWeatherTail();
	Passed &= Expect("phase durations must all be positive", !WorkerEmissionScheduler::Start(0, {1, 1}, {2, 2}, {0, 1, 1}, 1) && !WorkerEmissionScheduler::Start(0, {1, 1}, {2, 2}, {1, 0, 1}, 1) && !WorkerEmissionScheduler::Start(0, {1, 1}, {2, 2}, {1, 1, 0}, 1));
	Passed &= CheckPlaybackIdentity();
	Passed &= CheckBoundarySchedule();
	constexpr u64 Hour = 3600000;
	Passed &= Expect("daytime effects use game hours 05 through 20 across calendar days", !WorkerEmissionIsDay(5 * Hour - 1) && WorkerEmissionIsDay(5 * Hour) && WorkerEmissionIsDay(21 * Hour - 1) && !WorkerEmissionIsDay(21 * Hour) && WorkerEmissionIsDay(29 * Hour) && !WorkerEmissionIsDay(48 * Hour));
	return Passed;
}
} // namespace WorkerEmissionSchedulerTests
