#include "../../../xrGame/Multiplayer/PerceptionClock.h"
#include "../../../xrGame/Multiplayer/SurvivorSatiety.h"

#include <cmath>
#include <cstdio>

namespace SurvivorSatietyTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckRules()
{
	PlayerAddiction Satiety{.Current = 1.f, .Variability = .5f, .Critical = .5f, .PowerBoost = .125f, .HealthBoost = .25f};
	const auto Surviving = AdvanceSatiety(Satiety, SatietyMode::Survival, .5f, .125f, true);
	bool Passed = Expect("survival effects use the updated satiety and the authored boost rates",
		Satiety.Current == .75f && Surviving.Health == .0625f && Surviving.Power == .09375f);
	const auto Deathmatch = AdvanceSatiety(Satiety, SatietyMode::LegacyMultiplayer, .5f, .125f, false);
	Passed &= Expect("legacy multiplayer keeps satiety and applies its original stamina recovery",
		Satiety.Current == .75f && Deathmatch.Health == 0.f && Deathmatch.Power == .125f);

	const auto Protected = AdvanceSatiety(Satiety, SatietyMode::Survival, .5f, .125f, false);
	Passed &= Expect("survivors with condition effects disabled still age satiety without health or stamina effects",
		Satiety.Current == .5f && Protected.Health == 0.f && Protected.Power == 0.f);
	const auto Hit = AdvanceSatiety(Satiety, SatietyMode::Survival, 0.f, .125f, true);
	Passed &= Expect("a hit that consumes no condition time has no hunger side effects",
		Satiety.Current == .5f && Hit.Health == 0.f && Hit.Power == 0.f);
	const auto Hungry = AdvanceSatiety(Satiety, SatietyMode::Survival, .5f, .125f, true);
	Passed &= Expect("below the critical reading hunger reduces health and weights stamina recovery",
		Satiety.Current == .25f && Hungry.Health == -.0625f && Hungry.Power == .03125f);
	const auto Starving = AdvanceSatiety(Satiety, SatietyMode::Survival, 2.f, .125f, true);
	Passed &= Expect("satiety stops at zero and the configured starvation health effect still applies",
		Satiety.Current == 0.f && Starving.Health == -.5f && Starving.Power == 0.f);
	Passed &= Expect("critical thresholds at the endpoints have finite effects and zero effect at equality",
		SatietyHealthFactor(0.f, 0.f) == 0.f && SatietyHealthFactor(1.f, 1.f) == 0.f &&
		SatietyHealthFactor(0.f, 1.f) == -1.f && SatietyHealthFactor(1.f, 0.f) == 1.f);
	return Passed;
}

class Worker
{
public:
	bool Advance(std::chrono::milliseconds WallTime, bool Paused = false)
	{
		const auto NoOp = [](u64) { return true; };
		return Driver.Advance(WorkerFixedTickDriver::TimePoint{} + WallTime, Paused, NoOp, [&](u64) {
			const auto Time = PerceptionClock::Worker(static_cast<u32>(WallTime.count()), &Driver.Authority()).SimulationTime();
			if (!Time)
			{
				return false;
			}
			const auto Result = AdvanceSatiety(Satiety, SatietyMode::Survival, Clock.Advance(*Time), 0.f, true);
			Health += Result.Health;
			Power += Result.Power;
			return true;
		}, NoOp, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
	}

	WorkerFixedTickDriver Driver{WorkerFixedTickDriver::TimePoint{}};
	WorkerSatietyClock Clock;
	PlayerAddiction Satiety{.Current = 1.f, .Variability = .5f, .Critical = .5f, .PowerBoost = .125f, .HealthBoost = .25f};
	float Health = 0.f;
	float Power = 0.f;
};

bool CheckWorkerClock()
{
	Worker Bundled;
	Worker Regular;
	bool Passed = Expect("catch-up and regular scheduling produce the same satiety, health and stamina effects",
		Bundled.Advance(20ms) && Bundled.Advance(80ms) &&
		Regular.Advance(20ms) && Regular.Advance(40ms) && Regular.Advance(60ms) && Regular.Advance(80ms) &&
		Bundled.Driver.CompletedTick() == 4 && std::abs(Bundled.Satiety.Current - .97f) < .00001f &&
		Bundled.Satiety.Current == Regular.Satiety.Current && Bundled.Health == Regular.Health && Bundled.Power == Regular.Power);

	const auto BeforePause = Bundled.Satiety.Current;
	Passed &= Expect("pause and resume consume no wall-clock time, and the next tick resumes ordinary decay",
		Bundled.Advance(2000ms, true) && Bundled.Advance(3500ms, true) && Bundled.Advance(4200ms) &&
		Bundled.Satiety.Current == BeforePause && Bundled.Driver.CompletedTick() == 4 && Bundled.Advance(4220ms) &&
		Bundled.Driver.CompletedTick() == 5 && std::abs(Bundled.Satiety.Current - .96f) < .00001f &&
		Regular.Satiety.Current == BeforePause);

	WorkerSatietyClock Clock;
	Passed &= Expect("a restored actor anchors its own clock and repeated or older samples consume no time",
		Clock.Advance(1000) == 0.f && Clock.Advance(1000) == 0.f && Clock.Advance(980) == 0.f &&
		std::abs(Clock.Advance(1040) - .04f) < .00001f);
	Clock.Reset();
	Passed &= Expect("reinitializing the body drops the previous clock stamp", Clock.Advance(4000) == 0.f);
	return Passed;
}
}

bool Run()
{
	const bool Rules = CheckRules();
	const bool Clock = CheckWorkerClock();
	return Rules && Clock;
}
}
