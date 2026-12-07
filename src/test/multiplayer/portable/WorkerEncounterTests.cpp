#include "../../../xrGame/Multiplayer/WorkerEncounter.h"
#include "../../../xrGame/Multiplayer/WorkerEncounterSpawn.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"

#include <cstdio>
#include <vector>

namespace
{
using namespace Multiplayer;
using Mark = WorkerEncounter::Mark;
using Stage = WorkerEncounter::Stage;
using Activation = std::pair<u64, Stage>;
constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };

std::vector<Activation> Run(u64 Partition, bool Abort)
{
	WorkerFixedTickDriver Driver{Start};
	WorkerEncounter Encounter;
	std::vector<Activation> Activations;
	bool Valid = true;
	for (u64 Time = Partition; Time <= 64 && Driver.IsReady(); Time += Partition)
	{
		(void)Driver.Advance(Start + Time * FixedStepClock::Period, false, [&](u64 Tick) {
			if (const auto Stage = Encounter.OpenStage(Tick))
			{
				Activations.emplace_back(Tick, *Stage);
			}
			Valid &= !Encounter.OpenStage(Tick);
			return true;
		}, NoOp, NoOp, [](u64, u32) { return true; }, NoOp, NoOp, [Abort](u64 Tick) { return !Abort || Tick != 2; },
			[&](u64 Tick) {
				if (Tick == 1) { Valid &= Encounter.Record(Tick, Mark::Seeded); }
				if (Tick == 2)
				{
					Valid &= Encounter.Record(Tick, Mark::Steered);
					Valid &= Encounter.Record(Tick, Mark::Melee);
					Valid &= !Encounter.OpenStage(Tick);
				}
				if (Tick == 4) { Valid &= Encounter.Record(Tick, Mark::Stalker); }
				if (Tick == 5) { Valid &= Encounter.Record(Tick, Mark::Armed); }
				if (Tick == 55)
				{
					Valid &= Encounter.Record(Tick, Mark::Exploded);
					Valid &= Encounter.Record(Tick, Mark::Grenade);
				}
				if (Tick == 58) { Valid &= Encounter.Record(Tick, Mark::Anomaly); }
			});
	}
	return Valid && (Abort ? !Encounter.IsComplete() && Driver.CompletedTick() == 1 : Encounter.IsComplete())
		? Activations : std::vector<Activation>{};
}

bool CheckOrder()
{
	WorkerEncounter Encounter;
	return Encounter.OpenStage(1) == Stage::Mutant && !Encounter.Record(1, Mark::Melee) &&
		Encounter.Record(1, Mark::Seeded) && !Encounter.Record(1, Mark::Steered) && Encounter.Record(2, Mark::Steered) &&
		!Encounter.Record(3, Mark::Grenade) && Encounter.Record(3, Mark::Melee) && !Encounter.Record(3, Mark::Stalker) &&
		Encounter.OpenStage(4) == Stage::Stalker && Encounter.Record(4, Mark::Stalker) &&
		Encounter.OpenStage(5) == Stage::Grenade && Encounter.Record(5, Mark::Armed) &&
		!Encounter.Record(54, Mark::Exploded) && !Encounter.Record(56, Mark::Exploded) &&
		Encounter.Record(55, Mark::Exploded) && Encounter.Record(56, Mark::Grenade) &&
		Encounter.OpenStage(57) == Stage::Anomaly && !Encounter.Expired(57 + WorkerEncounter::StageTimeout - 1) &&
		Encounter.Expired(57 + WorkerEncounter::StageTimeout) && Encounter.Record(58, Mark::Anomaly) &&
		!Encounter.OpenStage(59) && !Encounter.Record(59, Mark::Anomaly);
}

std::vector<u8> Spawn(std::string_view Name, std::size_t Field = 0, u8 Value = 0)
{
	std::vector<u8> Bytes{u8(M_SPAWN), 0, 'f', 'i', 'x', 't', 'u', 'r', 'e', 0};
	Bytes.insert(Bytes.end(), Name.begin(), Name.end());
	Bytes.push_back(0);
	xr_array<u8, 50> State{};
	for (std::size_t Index = 28; Index <= 33; ++Index)
	{
		State[Index] = 0xff; // Unassigned object, parent and phantom IDs.
	}
	State[34] = u8(M_SPAWN_VERSION);
	State[36] = 135;
	State[46] = 4;
	State[Field] = Value;
	Bytes.insert(Bytes.end(), State.begin(), State.end());
	return Bytes;
}

bool CheckFixture()
{
	for (std::size_t Index = 0; Index < WorkerEncounter::FixtureNames.size(); ++Index)
	{
		const auto Slot = WorkerEncounterSpawnSlot(Spawn(WorkerEncounter::FixtureNames[Index]));
		if (!Slot || *Slot != Index)
		{
			return false;
		}
	}
	const auto Ordinary = WorkerEncounterSpawnSlot(Spawn("prop"));
	auto Truncated = Spawn("w3_boar");
	Truncated.pop_back();
	return Ordinary && !Ordinary->has_value() && !WorkerEncounterSpawnSlot(Truncated) &&
		!WorkerEncounterSpawnSlot(Spawn("w3_boar", 26, 1)) &&
		!WorkerEncounterSpawnSlot(Spawn("w3_boar", 28, 1)) &&
		!WorkerEncounterSpawnSlot(Spawn("w3_boar", 30, 1)) &&
		!WorkerEncounterSpawnSlot(Spawn("w3_boar", 32, 1)) &&
		!WorkerEncounterSpawnSlot(Spawn("w3_boar", 34, u8(M_SPAWN_VERSION | M_SPAWN_OBJECT_ASPLAYER)));
}
}

int main()
{
	const std::vector<Activation> Expected{{1, Stage::Mutant}, {3, Stage::Stalker}, {5, Stage::Grenade}, {56, Stage::Anomaly}};
	if (Run(1, false) != Expected || Run(4, false) != Expected || Run(4, true) != std::vector<Activation>{{1, Stage::Mutant}} ||
		!CheckOrder() || !CheckFixture())
	{
		std::fputs("Combined worker encounter advanced outside its committed stage order.\n", stderr);
		return 1;
	}
	return 0;
}
