#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerMutantMeleeProbe.h"

#include <cstdio>
#include <vector>

namespace
{
using namespace Multiplayer;
using Probe = WorkerMutantMeleeProbe;
constexpr WorkerObjectLifetime Mutant{10, 4};
constexpr WorkerObjectLifetime Target{11, 5};
constexpr WorkerObjectLifetime Reused{10, 6};
constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };

struct Fixture
{
	WorkerFixedTickDriver Driver{Start};
	Probe Fight{Mutant, Target};
	std::vector<Probe::Evidence> Events;
	u64 Elapsed = 0;

	template <class Pose, class Resolve>
	bool Advance(u64 Ticks, Pose ObservePose, Resolve ApplyDamage)
	{
		Elapsed += Ticks;
		return Driver.Advance(Start + FixedStepClock::Period * Elapsed, false, NoOp, NoOp,
			[this](u64 Tick) {
				if (Tick > 2)
				{
					Fight.ObserveRoute(Driver.Authority(), Tick == 3 ? Reused : Mutant);
				}
				return true;
			}, [](u64, u32) { return true; }, ObservePose, NoOp, ApplyDamage,
			[this](u64 Tick) {
				if (const auto Event = Fight.Publish(Driver.Authority(), Tick); Event)
				{
					Events.push_back(*Event);
				}
			}).has_value();
	}
};

std::vector<Probe::Evidence> RunEncounter(u64 TicksPerFrame)
{
	Fixture Test;
	for (u64 Time = 0; Time < 8; Time += TicksPerFrame)
	{
		if (!Test.Advance(TicksPerFrame, [&](u64 Tick) {
			// A displaced pose without this life staging a route cannot count as steering.
			const float X = Tick == 1 ? 0.f : Tick < 4 ? .25f : Tick == 4 ? .74f : .75f;
			if (Tick != 7)
			{
				Test.Fight.ObservePose(Test.Driver.Authority(), Mutant, {X, 0.f});
			}
			if (Tick == 6)
			{
				Test.Fight.ObserveWound(Test.Driver.Authority(), Mutant, Target, Mutant);
			}
			return true;
		}, [&](u64 Tick) {
			const auto& Authority = Test.Driver.Authority();
			if (Tick == 2 || Tick == 7 || Tick == 8)
			{
				Test.Fight.ObserveWound(Authority, Mutant, Target, Mutant);
			}
			if (Tick == 5)
			{
				Test.Fight.ObserveWound(Authority, Reused, Target, Reused);
				Test.Fight.ObserveWound(Authority, Mutant, {Target.Id, Target.Birth + 1}, Mutant);
				Test.Fight.ObserveWound(Authority, Mutant, Target, Target);
			}
			return true;
		}))
		{
			return {};
		}
	}
	return Test.Events;
}

bool AbortedAndSameTick()
{
	const auto Run = [](bool Commit) {
		Fixture Test;
		const bool Advanced = Test.Advance(4, [&](u64 Tick) {
			Test.Fight.ObservePose(Test.Driver.Authority(), Mutant, {Tick == 4 ? .5f : 0.f, 0.f});
			return true;
		}, [&](u64 Tick) {
			if (Tick != 4)
			{
				return true;
			}
			Test.Fight.ObserveWound(Test.Driver.Authority(), Mutant, Target, Mutant);
			return Commit;
		});
		return std::pair{Advanced, Test.Events};
	};
	return Run(false) == std::pair{false, std::vector<Probe::Evidence>{{1, true, false, false, false}}} &&
		Run(true) == std::pair{true, std::vector<Probe::Evidence>{{1, true, false, false, false}, {4, false, true, true, false}}};
}

bool MissingRequiresSeedAndDeadline()
{
	Fixture Test;
	for (u64 Tick = 1; Tick <= Probe::DeadlineTicks + 3; ++Tick)
	{
		if (!Test.Advance(1, [&](u64 Active) {
			if (Active == 3)
			{
				Test.Fight.ObservePose(Test.Driver.Authority(), Mutant, {0.f, 0.f});
			}
			return true;
		}, NoOp))
		{
			return false;
		}
	}
	return Test.Events == std::vector<Probe::Evidence>{{3, true, false, false, false},
		{3 + Probe::DeadlineTicks, false, false, false, true}};
}
}

int main()
{
	const std::vector<Probe::Evidence> Expected{{1, true, false, false, false},
		{5, false, true, false, false}, {8, false, false, true, false}};
	if (RunEncounter(1) != Expected || RunEncounter(4) != Expected || !AbortedAndSameTick() || !MissingRequiresSeedAndDeadline())
	{
		std::fputs("Mutant probe did not preserve committed steering and attributed melee across worker ticks.\n", stderr);
		return 1;
	}
	return 0;
}
