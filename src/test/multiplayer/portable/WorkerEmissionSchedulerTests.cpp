#include "../../../xrEngine/WorkerWeatherTimeline.h"
#include "../../../xrGame/Multiplayer/WorkerBoundary.h"
#include "../../../xrGame/Multiplayer/WorkerEmissionScheduler.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerGameClock.h"

#include <cstdio>
#include <vector>

namespace WorkerEmissionSchedulerTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;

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
	auto Scheduler = WorkerEmissionScheduler::Start(10000, Initial, Repeat, 1).value();
	std::vector<u64> Requests;
	const auto Advance = [&](u64 GameTime, u64 Weather, u64 Result = 0)
	{
		Scheduler.Advance(GameTime, Weather, [&]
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
	Advance(23999, 0);
	Advance(24000, 0, 13);
	Passed &= Expect("replacing the worker's effect starts cooldown once, even with other weather playing", Requests == std::vector<u64>{15000, 15000, 24000});

	Advance(25000, 0);
	Advance(10000000, 0, 14);
	Passed &= Expect("a large forward jump starts one emission without replaying missed intervals", Requests == std::vector<u64>{15000, 15000, 24000, 10000000});

	Passed &= Expect("delay ranges must be positive and ordered", !WorkerEmissionScheduler::Start(0, {0, 2}, Repeat, 1) && !WorkerEmissionScheduler::Start(0, Initial, {3, 2}, 1));
	return Passed;
}

bool CheckClockRewind()
{
	auto Scheduler = WorkerEmissionScheduler::Start(10000, {2, 2}, {3, 3}, 1).value();
	std::vector<u64> Requests;
	const auto Advance = [&](u64 At)
	{
		Scheduler.Advance(At, 0, [&]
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
	using Visit = std::pair<u64, int>;
	const auto Run = [](bool CatchUp, bool Pause)
	{
		bool Valid = true;
		WorkerFixedTickDriver Driver(Start);
		WorkerMapClocks Clocks(0, 50.f, 0, 1.f);
		auto Weather = WeatherTimeline::Start(0, WeatherTrack{1, {{0, 1}}}).value();
		auto Scheduler = WorkerEmissionScheduler::Start(0, {2, 2}, {2, 2}, 1).value();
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
					Scheduler.Advance(Clocks.Game().Time(), Weather.ActiveEffectId(), [&]
									  {
						Valid &= Weather.StartEffect(WeatherTrack{2, {{40, 2}}}, 0);
						return Weather.ActiveEffectId(); });
				};
				return RunWorkerBoundary(ApplyWorld, AdvanceClocks, SampleWeather, UpdateWeather, UpdateEmission);
			};
			const auto Decide = [&](u64 Tick)
			{
				Visits.emplace_back(Tick, Weather.Read().Name);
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
			Valid &= Visits == std::vector<Visit>{{1, 1}};
		}
		for (auto Elapsed = 0ms; Elapsed < 120ms;)
		{
			const auto Interval = CatchUp ? 60ms : 20ms;
			Valid &= Advance(Interval, false);
			Elapsed += Interval;
		}
		Valid &= !Advance(20ms, false) && WeatherTick == 7 && Clocks.Game().Time() == 7000 && Weather.Read().Name == 2;
		return Valid && Visits == std::vector<Visit>{{1, 1}, {2, 2}, {3, 2}, {4, 1}, {5, 1}, {6, 2}, {7, 2}};
	};
	return Expect("emissions run after weather and before decisions with catch-up, pauses and a rejected boundary", Run(false, false) && Run(true, false) && Run(true, true));
}
} // namespace

bool Run()
{
	bool Passed = CheckSchedule();
	Passed &= CheckClockRewind();
	Passed &= CheckPlaybackIdentity();
	Passed &= CheckBoundarySchedule();
	constexpr u64 Hour = 3600000;
	Passed &= Expect("daytime effects use game hours 05 through 20 across calendar days", !WorkerEmissionIsDay(5 * Hour - 1) && WorkerEmissionIsDay(5 * Hour) && WorkerEmissionIsDay(21 * Hour - 1) && !WorkerEmissionIsDay(21 * Hour) && WorkerEmissionIsDay(29 * Hour) && !WorkerEmissionIsDay(48 * Hour));
	return Passed;
}
} // namespace WorkerEmissionSchedulerTests
