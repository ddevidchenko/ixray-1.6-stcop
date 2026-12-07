#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerCombatProbe.h"

#include <cstdio>
#include <vector>

namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;
using Probe = WorkerStalkerCombatProbe;
using Mark = Probe::Mark;
using Body = Probe::Body;
using Weapon = Probe::WeaponTransition;

constexpr WorkerObjectLifetime First{4, 10};
constexpr WorkerObjectLifetime Second{9, 15};
constexpr WorkerObjectLifetime Firearm{12, 21};
constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

class Fixture
{
public:
	template <class Weapons, class Resolve>
	bool Advance(u64 Ticks, Weapons RunWeapons, Resolve ApplyCombat)
	{
		Now += FixedStepClock::Period * Ticks;
		return Driver.Advance(Now, false, NoOp, NoOp, NoOp, [](u64, u32) { return true; }, NoOp, RunWeapons, ApplyCombat,
			[this](u64 Tick) {
				const auto Evidence = Combat.Publish(Driver.Authority(), Tick, Bodies);
				Valid &= Evidence.has_value();
				if (Evidence)
				{
					for (const auto Event : *Evidence)
					{
						Log.emplace_back(Tick, Event);
					}
				}
				const auto Repeated = Combat.Publish(Driver.Authority(), Tick, Bodies);
				Valid &= Repeated && Repeated->Count == 0;
			}).has_value();
	}

	void AdvanceTo(u64 Tick)
	{
		for (u64 Expected = Driver.CompletedTick() + 1; Expected <= Tick; ++Expected)
		{
			if (!Advance(1, NoOp, NoOp) || Driver.CompletedTick() != Expected)
			{
				Valid = false;
				return;
			}
		}
	}

	WorkerFixedTickDriver Driver{Start};
	Probe Combat{{First, Second}};
	Probe::Bodies Bodies{{{First}, {Second}}};
	std::vector<std::pair<u64, Mark>> Log;
	bool Valid = true;

private:
	WorkerFixedTickDriver::TimePoint Now{Start};
};

bool CheckTimeline(u64 TicksPerFrame)
{
	Fixture Test;
	for (u64 Tick = 0; Tick < 4; Tick += TicksPerFrame)
	{
		if (!Test.Advance(TicksPerFrame, [&](u64 Active) {
			if (Active == 2)
			{
				Test.Combat.ObserveArmed(Test.Driver.Authority());
			}
			return true;
		}, [&](u64 Active) {
			if (Active == 2)
			{
				Test.Combat.ObserveHit(Test.Driver.Authority(), First, Second);
				Test.Bodies[1].Death = Body::DeathState::Scored;
			}
			return true;
		}))
		{
			return false;
		}
	}
	const decltype(Test.Log) Expected{{2, Mark::Armed}, {2, Mark::Hit}, {2, Mark::Death}};
	return Test.Valid && Test.Log == Expected;
}

bool CheckAbortedTick()
{
	Fixture Test;
	const bool Advanced = Test.Advance(4, [&](u64 Tick) {
		if (Tick == 2)
		{
			Test.Combat.ObserveArmed(Test.Driver.Authority());
		}
		return true;
	}, [&](u64 Tick) {
		if (Tick != 2)
		{
			return true;
		}
		Test.Combat.ObserveHit(Test.Driver.Authority(), First, Second);
		Test.Bodies[1].Death = Body::DeathState::Scored;
		return false;
	});
	return !Advanced && Test.Driver.CompletedTick() == 1 && Test.Log.empty() &&
		!Test.Combat.Publish(Test.Driver.Authority(), 2, Test.Bodies);
}

bool CheckAttribution()
{
	Fixture Test;
	const WorkerObjectLifetime Reused{First.Id, First.Birth + 1};
	bool Passed = Test.Advance(1, [&](u64) {
		Test.Combat.ObserveArmed(Test.Driver.Authority());
		Test.Combat.ObserveHit(Test.Driver.Authority(), First, Second);
		return true;
	}, [&](u64) {
		Test.Combat.ObserveHit(Test.Driver.Authority(), Reused, Second);
		Test.Combat.ObserveHit(Test.Driver.Authority(), Second, Second);
		return true;
	});
	Passed &= Test.Valid && Test.Log == decltype(Test.Log){{1, Mark::Armed}};

	Passed &= Test.Advance(1, NoOp, [&](u64) {
		Test.Combat.ObserveHit(Test.Driver.Authority(), Second, First);
		Test.Bodies[1].Death = Body::DeathState::Scored;
		return true;
	});
	Passed &= !Test.Valid && Test.Log == decltype(Test.Log){{1, Mark::Armed}};

	Fixture Replaced;
	Replaced.Bodies[0].Life = Reused;
	return Passed && Replaced.Advance(1, NoOp, NoOp) && !Replaced.Valid && Replaced.Log.empty();
}

bool CheckTimeout()
{
	Fixture Test;
	Test.Bodies[0].Pending = Weapon{Firearm, 1};
	if (!Test.Advance(1, [&](u64) {
		Test.Combat.ObserveArmed(Test.Driver.Authority());
		return true;
	}, NoOp))
	{
		return false;
	}
	Test.AdvanceTo(100);
	Test.Bodies[0].Pending = Weapon{{Firearm.Id, Firearm.Birth + 1}, 1};
	Test.AdvanceTo(199);
	Test.Bodies[0].Pending->State = 2;
	Test.AdvanceTo(299);
	const bool Waiting = Test.Driver.CompletedTick() == 299 && Test.Log == decltype(Test.Log){{1, Mark::Armed}};
	Test.AdvanceTo(301);
	return Waiting && Test.Valid && Test.Log == decltype(Test.Log){{1, Mark::Armed}, {300, Mark::Missing}};
}
}

int main()
{
	bool Passed = Expect("a lethal shot commits all ordered evidence at the actual tick across frame partitions",
		CheckTimeline(1) && CheckTimeline(4));
	Passed &= Expect("a failed resolve carries no encounter evidence", CheckAbortedTick());
	Passed &= Expect("only the correct live pair, damage phase and victim can establish a scored death", CheckAttribution());
	Passed &= Expect("the stall deadline measures the exact weapon birth and requested state in worker ticks", CheckTimeout());
	return Passed ? 0 : 1;
}
