#include "../../../xrGame/Multiplayer/StalkerFiringCycle.h"

#include <cstdio>
#include <vector>

namespace StalkerFiringCycleTests
{
namespace
{
using namespace Multiplayer;

enum class Command { Request, Cancel, Rearm };

class TestWeapon final : public IStalkerFiringCycle
{
public:
	bool IsEquipped() const override { return Equipped; }
	bool IsFiring() const override { return Firing; }
	bool BurstComplete() const override { return CompletedBurst; }

	void RequestFire() override
	{
		Commands.push_back(Command::Request);
		Firing |= StartsOnRequest;
		Equipped &= !UnequipsOnRequest;
	}

	void CancelFire() override
	{
		Commands.push_back(Command::Cancel);
	}

	bool Equipped = true;
	bool Firing = false;
	bool CompletedBurst = false;
	bool StartsOnRequest = false;
	bool UnequipsOnRequest = false;
	std::vector<Command> Commands;

private:
	void ClearCompletedBurst() override
	{
		Commands.push_back(Command::Rearm);
		CompletedBurst = false;
	}
};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckRepeatFire()
{
	TestWeapon Weapon;
	StalkerFireAction Action(StalkerFireMode::Repeat);
	Action.Begin(Weapon, false);
	Action.Update(Weapon, false);
	bool Passed = Expect("repeat fire retries until the weapon reports firing",
		Weapon.Commands == std::vector{Command::Request, Command::Request});

	Weapon.Firing = true;
	Action.Update(Weapon, false);
	Passed &= Expect("an active cycle needs no additional start command", Weapon.Commands.size() == 2);

	Action.Update(Weapon, true);
	Weapon.Firing = false;
	Action.Update(Weapon, false);
	Action.End(Weapon);
	Passed &= Expect("repeat fire stops for a friendly, resumes when clear and stops at action end",
		Weapon.Commands == std::vector{Command::Request, Command::Request, Command::Cancel, Command::Request, Command::Cancel});
	return Passed;
}

bool CheckFireNoReload()
{
	TestWeapon Weapon;
	StalkerFireAction Action(StalkerFireMode::Once);
	Action.Begin(Weapon, true);
	Action.Update(Weapon, true);
	bool Passed = Expect("a blocked activation stops fire and waits for clearance before requesting a cycle",
		Weapon.Commands == std::vector{Command::Cancel});

	Action.Update(Weapon, false);
	Action.Update(Weapon, false);
	Weapon.Firing = true;
	Action.Update(Weapon, false);
	Action.Update(Weapon, true);
	Weapon.Firing = false;
	Action.Update(Weapon, false);
	Action.End(Weapon);
	Passed &= Expect("fire no reload waits for start, cancels for a friendly and never restarts that cycle",
		Weapon.Commands == std::vector{Command::Cancel, Command::Request, Command::Request, Command::Cancel, Command::Cancel});

	Weapon.Commands.clear();
	Action.Begin(Weapon, false);
	Action.Update(Weapon, false);
	Passed &= Expect("a later activation can retry a new cycle",
		Weapon.Commands == std::vector{Command::Request, Command::Request});
	return Passed;
}

bool CheckEquipmentChange()
{
	TestWeapon Weapon;
	StalkerFireAction Action(StalkerFireMode::Repeat);
	Action.Begin(Weapon, false);
	Weapon.Equipped = false;
	Action.Update(Weapon, false);
	Action.Update(Weapon, true);
	Action.End(Weapon);
	return Expect("a replaced weapon sends neither start nor stop to the new active item",
		Weapon.Commands == std::vector{Command::Request});
}

bool CheckStartObservation()
{
	TestWeapon Weapon;
	Weapon.StartsOnRequest = true;
	StalkerFireAction Action(StalkerFireMode::Once);
	Action.Begin(Weapon, false);
	Weapon.Firing = false;
	Action.Update(Weapon, false);
	bool Passed = Expect("a start reported during command dispatch is observed before the next planner pass",
		Weapon.Commands == std::vector{Command::Request});

	Weapon.Commands.clear();
	Weapon.UnequipsOnRequest = true;
	Action.Begin(Weapon, false);
	Weapon.Equipped = true;
	Weapon.Firing = false;
	Weapon.UnequipsOnRequest = false;
	Action.Update(Weapon, false);
	Passed &= Expect("an equipment change during dispatch prevents observing start on an inactive weapon",
		Weapon.Commands == std::vector{Command::Request, Command::Request});
	return Passed;
}

bool CheckBurstRearm()
{
	TestWeapon Weapon;
	Weapon.CompletedBurst = true;
	Weapon.Equipped = false;
	Weapon.RearmBurst();
	bool Passed = Expect("a stowed weapon retains its completed burst", Weapon.BurstComplete() && Weapon.Commands.empty());
	Weapon.Equipped = true;
	Weapon.RearmBurst();
	Weapon.RearmBurst();
	Passed &= Expect("rearming consumes the completion once and sends no fire command",
		!Weapon.BurstComplete() && Weapon.Commands == std::vector{Command::Rearm});
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckRepeatFire();
	Passed &= CheckFireNoReload();
	Passed &= CheckEquipmentChange();
	Passed &= CheckStartObservation();
	Passed &= CheckBurstRearm();
	return Passed;
}
}

