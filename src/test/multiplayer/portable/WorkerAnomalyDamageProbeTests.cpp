#include "../../../xrGame/Multiplayer/WorkerAnomalyDamageProbe.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"

#include <cstdio>
#include <vector>

namespace
{
using namespace Multiplayer;
using Probe = WorkerAnomalyDamageProbe;
using Mark = Probe::Mark;
using Record = std::pair<u64, Mark>;
constexpr WorkerObjectLifetime Zone{5, 11};
constexpr WorkerObjectLifetime Target{8, 15};
constexpr WorkerObjectLifetime ReusedZone{Zone.Id, Zone.Birth + 1};
constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };

struct Fixture
{
	WorkerFixedTickDriver Driver{Start};
	Probe Check{Zone, Target};
	std::vector<Record> Output;
	u64 Elapsed = 0;
	bool Repeated = false;

	template <class Resolve>
	bool Advance(u64 Ticks, Resolve Run)
	{
		Elapsed += Ticks;
		return Driver.Advance(Start + Elapsed * FixedStepClock::Period, false, NoOp, NoOp, NoOp,
			[](u64, u32) { return true; }, NoOp, [&](u64) {
				Check.ObserveDamage(Driver.Authority(), Zone, Target, Zone);
				return true;
			}, Run, [&](u64 Tick) {
				for (const auto Event : Check.Publish(Driver.Authority(), Tick))
				{
					Output.emplace_back(Tick, Event);
				}
				Repeated |= Check.Publish(Driver.Authority(), Tick).Count != 0;
			}).has_value();
	}
};

std::vector<Record> RunEncounter(u64 FrameTicks, bool Abort, u64 HitTick = 6)
{
	Fixture Test;
	for (u64 Time = 0; Time < 8; Time += FrameTicks)
	{
		const bool Advanced = Test.Advance(FrameTicks, [&](u64 Tick) {
			const auto& Authority = Test.Driver.Authority();
			// A wound observed before the zone advances is not evidence from this step.
			Test.Check.ObserveDamage(Authority, Zone, Target, Zone);
			Test.Check.ObserveStep(Authority, Zone, 20, Tick == 4 || Tick == 6);
			Test.Check.ObserveDamage(Authority, ReusedZone, Target, Zone);
			Test.Check.ObserveDamage(Authority, Zone, {Target.Id, Target.Birth + 1}, Zone);
			Test.Check.ObserveDamage(Authority, Zone, Target, ReusedZone);
			if (Tick == HitTick)
			{
				Test.Check.ObserveDamage(Authority, Zone, Target, Zone);
			}
			return !(Abort && Tick == 6);
		});
		if (!Advanced)
		{
			return Abort && Test.Driver.CompletedTick() == 5 ? Test.Output : std::vector<Record>{};
		}
	}
	return Test.Repeated ? std::vector<Record>{} : Test.Output;
}

bool CheckClock()
{
	Fixture WrongElapsed;
	const bool Stepped = WrongElapsed.Advance(4, [&](u64 Tick) {
		const auto& Authority = WrongElapsed.Driver.Authority();
		WrongElapsed.Check.ObserveStep(Authority, Zone, Tick == 2 ? 40 : 20, Tick == 2);
		WrongElapsed.Check.ObserveDamage(Authority, Zone, Target, Zone);
		return true;
	});

	Fixture Skipped;
	const bool Ran = Skipped.Advance(4, [&](u64 Tick) {
		const auto& Authority = Skipped.Driver.Authority();
		Skipped.Check.ObserveStep(Authority, Tick == 2 ? ReusedZone : Zone, 20, Tick == 2);
		return true;
	});

	Fixture Duplicated;
	const bool Repeated = Duplicated.Advance(4, [&](u64 Tick) {
		const auto& Authority = Duplicated.Driver.Authority();
		Duplicated.Check.ObserveStep(Authority, Zone, 20, false);
		if (Tick == 2)
		{
			Duplicated.Check.ObserveStep(Authority, Zone, 20, true);
		}
		return true;
	});
	const std::vector<Record> Expected{{1, Mark::Advanced}, {2, Mark::WrongStep}};
	return Stepped && Ran && Repeated && WrongElapsed.Output == Expected && Skipped.Output == Expected &&
		Duplicated.Output == Expected;
}

bool CheckDeadline()
{
	Fixture Test;
	while (Test.Elapsed <= Probe::DeadlineTicks)
	{
		if (!Test.Advance(4, [&](u64 Tick) {
			const auto& Authority = Test.Driver.Authority();
			Test.Check.ObserveStep(Authority, Zone, 20, Tick == 4);
			return true;
		}))
		{
			return false;
		}
	}
	return Test.Output == std::vector<Record>{{1, Mark::Advanced}, {4, Mark::Blowout}, {1 + Probe::DeadlineTicks, Mark::Missing}};
}
}

int main()
{
	const std::vector<Record> Expected{{1, Mark::Advanced}, {4, Mark::Blowout}, {6, Mark::Damage}};
	if (RunEncounter(1, false) != Expected || RunEncounter(4, false) != Expected ||
		RunEncounter(4, false, 4) != std::vector<Record>{{1, Mark::Advanced}, {4, Mark::Blowout}, {4, Mark::Damage}} ||
		RunEncounter(4, true) != std::vector<Record>{{1, Mark::Advanced}, {4, Mark::Blowout}})
	{
		std::fputs("Anomaly advance, blowout and attributed damage must commit on their real worker ticks.\n", stderr);
		return 1;
	}
	if (!CheckClock() || !CheckDeadline())
	{
		std::fputs("The anomaly checkpoint did not reject a wrong step or a missed damage deadline.\n", stderr);
		return 1;
	}
	return 0;
}
