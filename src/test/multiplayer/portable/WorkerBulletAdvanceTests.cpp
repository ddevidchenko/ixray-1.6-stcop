#include "../../../xrGame/Multiplayer/WorkerBulletAdvance.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <vector>

namespace WorkerBulletAdvanceTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOpPhase = [](u64) { return true; };

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "Worker bullets: %s\n", Detail);
	}
	return Passed;
}

bool HasBudget(WorkerBulletBudget Budget, u32 Substeps, float Seconds)
{
	return Budget.Substeps == Substeps && std::abs(Budget.SubstepSeconds * Budget.Substeps - Seconds) < 0.000001f;
}

struct Flight
{
	u64 Tick;
	u64 Launch;
	u32 Substeps;

	bool operator==(const Flight&) const = default;
};

class Fixture
{
public:
	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused = false)
	{
		return Driver.Advance(Now, Paused, NoOpPhase, [this](u64 Tick) {
			PhaseOrder &= !Bullets.Run(Driver.Authority(), WorkerBulletBudget{}, [](float) {}, [] {}, [] {});
			// A legacy scheduled emitter also enters the worker launch queue.
			if (Tick == 2)
			{
				Pending.push_back(102);
			}
			return true;
		}, NoOpPhase, [this](u64 Tick, u32 Substep) {
			return Tick != FailPhysicsAt || Substep != 2;
		}, [this](u64 Tick) {
			CapturedAt = Tick;
			return true;
		}, [this](u64 Tick) {
			Pending.push_back(Tick);
			const auto Budget = Stopped ? WorkerBulletBudget{} : WorkerBulletBudget::ForTick(100, 3.f);
			return Bullets.Run(Driver.Authority(), Budget, [&](float Seconds) {
				PhaseOrder &= CapturedAt == Tick && Driver.CompletedTick() == Tick - 1 && !PendingImpact;
				PhaseOrder &= std::abs(Seconds - .01f) < .000001f;
				for (const auto Launch : Active)
				{
					const auto FlightFor = [=](const Flight& Visit) { return Visit.Tick == Tick && Visit.Launch == Launch; };
					const auto Visit = std::ranges::find_if(Flights, FlightFor);
					if (Visit == Flights.end())
					{
						Flights.push_back({Tick, Launch, 1});
					}
					else
					{
						++Visit->Substeps;
					}
				}
				PendingImpact = std::ranges::find(Active, 100) != Active.end();
			}, [&] {
				if (PendingImpact)
				{
					Impacts.push_back(Tick);
					std::erase(Active, 100);
					PendingImpact = false;
				}
			}, [&] {
				PhaseOrder &= !Bullets.Run(Driver.Authority(), Budget, [](float) {}, [] {}, [] {});
				Advanced.push_back(Tick);
				Active.insert(Active.end(), Pending.begin(), Pending.end());
				Pending.clear();
			});
		}, NoOpPhase, [this](u64 Tick) {
			PhaseOrder &= !Advanced.empty() && Advanced.back() == Tick && Pending.empty() &&
				!PendingImpact && Driver.CompletedTick() == Tick;
			Published.push_back(Tick);
		});
	}

	WorkerFixedTickDriver Driver{Start};
	WorkerBulletAdvance Bullets;
	std::vector<u64> Active;
	std::vector<u64> Pending;
	std::vector<u64> Advanced;
	std::vector<u64> Published;
	std::vector<Flight> Flights;
	std::vector<u64> Impacts;
	u64 FailPhysicsAt = 0;
	bool Stopped = false;
	bool PhaseOrder = true;

private:
	u64 CapturedAt = 0;
	bool PendingImpact = false;
};

bool CheckCatchUpAndLaunchOrder()
{
	Fixture Combined;
	Combined.Pending.push_back(100);
	const bool BeforeTick = !Combined.Bullets.Run(Combined.Driver.Authority(), WorkerBulletBudget{},
		[](float) {}, [] {}, [] {}) && Combined.Advance(Start + 19ms).has_value() &&
		Combined.Advanced.empty() && Combined.Active.empty() && Combined.Pending == std::vector<u64>{100};

	Fixture Partitioned;
	Partitioned.Pending.push_back(100);
	bool Updates = Combined.Advance(Start + 60ms).has_value();
	for (int Frame = 1; Frame <= 3; ++Frame)
	{
		Updates &= Partitioned.Advance(Start + 20ms * Frame).has_value();
	}

	bool Passed = Expect("flight only runs for due ticks after pose capture and before publication",
		BeforeTick && Updates && Combined.PhaseOrder && Partitioned.PhaseOrder &&
		Combined.Published == std::vector<u64>{1, 2, 3} &&
		Combined.Advanced == Partitioned.Advanced && Combined.Published == Partitioned.Published);
	Passed &= Expect("a launch first travels on the following tick for either emission path",
		Combined.Flights == std::vector<Flight>{{2, 100, 1}, {2, 1, 6}, {3, 1, 6}, {3, 102, 6}, {3, 2, 6}} &&
		Combined.Flights == Partitioned.Flights);
	Passed &= Expect("impacts and removals are dispatched once before the next substep or publication",
		Combined.PhaseOrder && Combined.Impacts == std::vector<u64>{2} && Combined.Impacts == Partitioned.Impacts);
	return Passed;
}

bool CheckPauseAndStops()
{
	Fixture Host;
	Host.Pending.push_back(100);
	const bool Paused = Host.Advance(Start + 1s, true).has_value() && Host.Advance(Start + 2s).has_value();
	bool Passed = Expect("pausing discards elapsed wall time without moving or promoting bullets",
		Paused && Host.Advanced.empty() && Host.Active.empty() && Host.Pending == std::vector<u64>{100});
	Host.Stopped = true;
	Passed &= Expect("the projectile stop switch freezes flight while the worker still publishes ticks",
		Host.Advance(Start + 2040ms).has_value() && Host.Published == std::vector<u64>{1, 2} && Host.Flights.empty());
	Host.Stopped = false;
	Passed &= Expect("resuming flight spends just the next tick's budget",
		Host.Advance(Start + 2060ms).has_value() && Host.Flights == std::vector<Flight>{{3, 100, 1}, {3, 1, 6}, {3, 102, 6}, {3, 2, 6}});
	Host.FailPhysicsAt = 4;
	Passed &= Expect("a failed solver tick stops before bullet travel and cannot replay",
		!Host.Advance(Start + 2080ms) && !Host.Advance(Start + 2100ms) && Host.Driver.CompletedTick() == 3 &&
		Host.Advanced == std::vector<u64>{1, 2, 3});
	return Passed;
}

bool CheckStepBudget()
{
	bool Passed = Expect("substeps spend exactly the scaled budget at default, modded and non-divisor frequencies",
		HasBudget(WorkerBulletBudget::ForTick(100, 1.f), 2, .02f) &&
		HasBudget(WorkerBulletBudget::ForTick(100, 3.f), 6, .06f) &&
		HasBudget(WorkerBulletBudget::ForTick(60, 1.f), 2, .02f) &&
		HasBudget(WorkerBulletBudget::ForTick(10, 1.f), 1, .02f));
	// Supply runtime values so the same check can run with finite-only floating-point optimization.
	const volatile u32 NotANumber = 0x7fc00000u;
	const volatile u32 Infinity = 0x7f800000u;
	Passed &= Expect("invalid settings spend no budget and extreme settings obey console limits",
		HasBudget(WorkerBulletBudget::ForTick(0, 1.f), 0, 0.f) &&
		HasBudget(WorkerBulletBudget::ForTick(100, 0.f), 0, 0.f) &&
		HasBudget(WorkerBulletBudget::ForTick(100, -1.f), 0, 0.f) &&
		HasBudget(WorkerBulletBudget::ForTick(100, std::bit_cast<float>(static_cast<u32>(NotANumber))), 0, 0.f) &&
		HasBudget(WorkerBulletBudget::ForTick(100, std::bit_cast<float>(static_cast<u32>(Infinity))), 0, 0.f) &&
		HasBudget(WorkerBulletBudget::ForTick(100, .000001f), 1, .00002f) &&
		HasBudget(WorkerBulletBudget::ForTick(100000, 1000.f), 200, .2f));
	return Passed;
}
}

bool Run()
{
	const bool CatchUp = CheckCatchUpAndLaunchOrder();
	const bool Stopped = CheckPauseAndStops();
	return CheckStepBudget() && CatchUp && Stopped;
}
}

