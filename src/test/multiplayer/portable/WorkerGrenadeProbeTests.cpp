#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerGrenadeFuse.h"
#include "../../../xrGame/Multiplayer/WorkerGrenadeProbe.h"

#include <cstdio>
#include <vector>

namespace
{
using namespace Multiplayer;
using Probe = WorkerGrenadeProbe;
using Mark = Probe::Mark;
using Record = std::pair<u64, Mark>;
constexpr WorkerObjectLifetime Grenade{7, 12};
constexpr WorkerObjectLifetime Target{8, 15};
constexpr WorkerObjectLifetime Other{9, 20};
constexpr u64 Armed = 3;
constexpr u64 Due = Armed + 50;
constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };

struct Fixture
{
	WorkerFixedTickDriver Driver{Start};
	Coop::WorkerGrenadeFuse Fuse;
	Probe Check{Grenade, Target, Target};
	std::vector<Record> Output;
	u64 Elapsed = 0;
	bool Repeated = false;

	template <class Resolve>
	bool Advance(u64 Ticks, Resolve Run)
	{
		Elapsed += Ticks;
		return Driver.Advance(Start + Elapsed * FixedStepClock::Period, false, NoOp, NoOp, NoOp,
			[](u64, u32) { return true; }, NoOp, NoOp, [&](u64 Tick) {
				if (Tick == Armed)
				{
					if (!Fuse.Arm(Driver.Authority(), Probe::FuseMilliseconds))
					{
						return false;
					}
					Check.ObserveArmed(Driver.Authority(), Grenade);
				}
				return Run(Tick);
			}, [&](u64 Tick) {
				for (const auto Event : Check.Publish(Driver.Authority(), Tick))
				{
					Output.emplace_back(Tick, Event);
				}
				Repeated |= Check.Publish(Driver.Authority(), Tick).Count != 0;
			}).has_value();
	}
};

std::vector<Record> RunGrenade(u64 FrameTicks, u64 HitTick, bool FailOnExplosion)
{
	Fixture Test;
	for (u64 Time = 0; Time < Due + 5; Time += FrameTicks)
	{
		const bool Advanced = Test.Advance(FrameTicks, [&](u64 Tick) {
			const auto& Authority = Test.Driver.Authority();
			if (Test.Fuse.Resolve(Authority))
			{
				Test.Check.ObserveDetonation(Authority, Grenade);
			}
			// Earlier damage, another initiator, and a reused weapon ID do not prove this blast.
			if (Tick == Due - 1)
			{
				Test.Check.ObserveBlast(Authority, Target, Target, Grenade);
			}
			if (Tick == Due)
			{
				Test.Check.ObserveDetonation(Authority, {Grenade.Id, Grenade.Birth + 1});
				Test.Check.ObserveBlast(Authority, Other, Target, Grenade);
				Test.Check.ObserveBlast(Authority, Target, {Target.Id, Target.Birth + 1}, Grenade);
				Test.Check.ObserveBlast(Authority, Target, Target, {Grenade.Id, Grenade.Birth + 1});
			}
			if (Tick == HitTick)
			{
				Test.Check.ObserveBlast(Authority, Target, Target, Grenade);
			}
			return !(FailOnExplosion && Tick == Due);
		});
		if (!Advanced)
		{
			return FailOnExplosion && Test.Driver.CompletedTick() == Due - 1 ? Test.Output : std::vector<Record>{};
		}
	}
	return Test.Repeated ? std::vector<Record>{} : Test.Output;
}

bool CheckDeadline(u64 ReportedDetonation, u64 LastTick, std::vector<Record> Expected)
{
	Fixture Test;
	while (Test.Elapsed < LastTick)
	{
		if (!Test.Advance(1, [&](u64 Tick) {
			if (Tick == ReportedDetonation)
			{
				Test.Check.ObserveDetonation(Test.Driver.Authority(), Grenade);
			}
			else if (Tick == Due)
			{
				Test.Check.ObserveDetonation(Test.Driver.Authority(), {Grenade.Id, Grenade.Birth + 1});
			}
			return true;
		}))
		{
			return false;
		}
	}
	return !Test.Repeated && Test.Output == Expected;
}
}

int main()
{
	const std::vector<Record> Immediate{{Armed, Mark::Armed}, {Due, Mark::Exploded}, {Due, Mark::Damage}};
	const std::vector<Record> Delayed{{Armed, Mark::Armed}, {Due, Mark::Exploded}, {Due + 3, Mark::Damage}};
	if (RunGrenade(1, Due, false) != Immediate || RunGrenade(4, Due, false) != Immediate ||
		RunGrenade(4, Due + 3, false) != Delayed ||
		RunGrenade(4, Due, true) != std::vector<Record>{{Armed, Mark::Armed}})
	{
		std::fputs("Grenade timing or blast attribution changed across worker tick partitions.\n", stderr);
		return 1;
	}
	if (!CheckDeadline(Due - 1, Due + 1, {{Armed, Mark::Armed}, {Due - 1, Mark::WrongTick}}) ||
		!CheckDeadline(Due + 1, Due + 1, {{Armed, Mark::Armed}, {Due, Mark::Missing}}) ||
		!CheckDeadline(Due, Due + Probe::BlastDeadlineTicks, {{Armed, Mark::Armed}, {Due, Mark::Exploded},
			{Due + Probe::BlastDeadlineTicks, Mark::Missing}}))
	{
		std::fputs("A mistimed or unproven grenade blast did not fail at its deadline.\n", stderr);
		return 1;
	}
	return 0;
}
