#include "../../../xrGame/Multiplayer/AuthoredAnomalyTypes.h"
#include "../../../xrGame/Multiplayer/WorkerAnomalyState.h"
#include "../../../xrGame/Multiplayer/WorkerLocalEvents.h"

#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
using namespace Multiplayer;

template <class T>
using List = std::vector<T>;
template <class Key, class Value>
using Table = std::unordered_map<Key, Value>;
using Definition = AuthoredAnomaly::Definition<std::string, List>;
using State = WorkerAnomalyState<Definition, Table>;

struct Fixture
{
	WorkerLocalEvents Registry;
	State Anomalies;

	WorkerObjectLifetime Spawn(u16 Id) { return {Id, Registry.Register(Id)}; }
	void Destroy(WorkerObjectLifetime Object)
	{
		Anomalies.RetireObject(Object);
		if (Object.IsAssigned() && Registry.Birth(Object.Id, Object.Birth) == Object.Birth)
		{
			Registry.Retire(Object.Id);
		}
	}
};

Definition MakeDefinition()
{
	Definition Zone;
	Zone.Layers.resize(3);
	Zone.Layers[0].MaxArtefacts = 3;
	Zone.Layers[0].Patrols = {"shared_path", "first_layer_path"};
	Zone.Layers[1].MaxArtefacts = 1;
	Zone.Layers[1].Patrols = {"shared_path"};
	Zone.Layers[2].MaxArtefacts = 0;
	return Zone;
}

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckLayers()
{
	Fixture Map;
	const auto Zone = Map.Spawn(10);
	const auto OtherZone = Map.Spawn(11);
	auto& Owner = Map.Anomalies;
	bool Passed = Expect("invalid birth, invalid ID, and out-of-range initial layers cannot create a zone",
		!Owner.RegisterZone({Zone.Id, 0}, MakeDefinition(), 0) && !Owner.RegisterZone({u16(-1), Zone.Birth}, MakeDefinition(), 0) &&
		!Owner.RegisterZone(Zone, MakeDefinition(), 3) && !Owner.RegisterZone(Zone, Definition{}, 0) && !Owner.Status(Zone));
	if (!Expect("register two zones with independent initial layers",
		Owner.RegisterZone(Zone, MakeDefinition(), 0) && Owner.RegisterZone(OtherZone, MakeDefinition(), 2)))
	{
		return false;
	}
	const auto* Authored = Owner.FindDefinition(Zone);
	Passed &= Expect("the zone owns the authored definition from registration",
		Authored && Authored->Layers[0].Patrols == List<std::string>{"shared_path", "first_layer_path"});
	Passed &= Expect("repeat registration and invalid switches leave the current zone intact",
		!Owner.RegisterZone(Zone, MakeDefinition(), 2) && !Owner.SetActiveLayer(Zone, 3) &&
		Owner.Status(Zone) == WorkerAnomalyZoneStatus{0, 0, 0});
	Passed &= Expect("a patrol index must belong to the current layer",
		!Owner.ReserveSpawn(Zone, 2) && Owner.Status(Zone) == WorkerAnomalyZoneStatus{0, 0, 0});
	Passed &= Expect("a zero-capacity layer cannot reserve a spawn and switching another zone does not change it",
		!Owner.ReserveSpawn(OtherZone, 0) && Owner.Status(OtherZone) == WorkerAnomalyZoneStatus{2, 0, 0});

	const auto First = Owner.ReserveSpawn(Zone, 1);
	const auto Second = Owner.ReserveSpawn(Zone, 0);
	const auto Pending = Owner.ReserveSpawn(Zone, 1);
	if (!Expect("a zone can reserve more slots than it has patrols", First && Second && Pending))
	{
		return false;
	}
	const auto FirstItem = Map.Spawn(20);
	const auto SecondItem = Map.Spawn(21);
	Passed &= Expect("an acknowledgement creates a live artefact and keeps the original layer and patrol",
		Owner.FinishSpawn(*First, FirstItem) && Owner.FinishSpawn(*Second, SecondItem) &&
		Owner.FindArtefact(FirstItem) == WorkerAnomalyArtefact{Zone, {0, 1}} && Owner.Status(Zone) == WorkerAnomalyZoneStatus{0, 1, 2});
	Passed &= Expect("selecting the same layer keeps its pending slot",
		Owner.SetActiveLayer(Zone, 0) && Owner.PendingSite(*Pending) == WorkerAnomalySpawnSite{0, 1});
	Passed &= Expect("switching layers cancels old pending slots and counts old live artefacts against the new cap",
		Owner.SetActiveLayer(Zone, 1) && !Owner.PendingSite(*Pending) && !Owner.FinishSpawn(*Pending, Map.Spawn(22)) &&
		Owner.Status(Zone) == WorkerAnomalyZoneStatus{1, 0, 2} && Owner.FindArtefact(FirstItem) == WorkerAnomalyArtefact{Zone, {0, 1}} &&
		!Owner.ReserveSpawn(Zone, 0));
	Passed &= Expect("a zone at its reduced cap remains full after the first pickup",
		Owner.ReleaseArtefact(FirstItem) && !Owner.ReserveSpawn(Zone, 0));
	Passed &= Expect("a second pickup lets the new layer reserve its own patrol",
		Owner.ReleaseArtefact(SecondItem) && Owner.ReserveSpawn(Zone, 0).has_value() && Owner.Status(Zone) == WorkerAnomalyZoneStatus{1, 1, 0});
	Passed &= Expect("returning to a previous layer does not revive its former pending work", Owner.SetActiveLayer(Zone, 0) &&
		!Owner.PendingSite(*Pending) && !Owner.FinishSpawn(*Pending, std::nullopt) && Owner.Status(Zone) == WorkerAnomalyZoneStatus{0, 0, 0});
	return Passed;
}

bool CheckSpawnResults()
{
	Fixture Map;
	auto& Owner = Map.Anomalies;
	const auto FirstZone = Map.Spawn(1);
	const auto SecondZone = Map.Spawn(2);
	if (!Expect("register two one-slot zones", Owner.RegisterZone(FirstZone, MakeDefinition(), 1) && Owner.RegisterZone(SecondZone, MakeDefinition(), 1)))
	{
		return false;
	}
	const auto Failed = Owner.ReserveSpawn(FirstZone, 0);
	const auto Unrelated = Owner.ReserveSpawn(SecondZone, 0);
	if (!Expect("reserve enough capacity for one spawn per zone", Failed && Unrelated))
	{
		return false;
	}
	bool Passed = Expect("a pending spawn consumes capacity before any artefact exists", !Owner.ReserveSpawn(FirstZone, 0) &&
		Owner.Status(FirstZone) == WorkerAnomalyZoneStatus{1, 1, 0});
	Passed &= Expect("a failed spawn releases only its own slot once", Owner.FinishSpawn(*Failed, std::nullopt) &&
		!Owner.FinishSpawn(*Failed, std::nullopt) && Owner.Status(FirstZone) == WorkerAnomalyZoneStatus{1, 0, 0} &&
		Owner.PendingSite(*Unrelated) == WorkerAnomalySpawnSite{1, 0});
	const auto Retry = Owner.ReserveSpawn(FirstZone, 0);
	if (!Expect("a replacement reservation has a fresh serial", Retry && Retry != Failed))
	{
		return false;
	}
	const auto Item = Map.Spawn(3);
	const auto OtherItem = Map.Spawn(4);
	const WorkerAnomalySpawnSlot WrongZone{SecondZone, Retry->Serial};
	Passed &= Expect("wrong-zone and late responses cannot consume the new slot", !Owner.FinishSpawn(WrongZone, Item) &&
		!Owner.FinishSpawn(*Failed, Item) && Owner.PendingSite(*Retry) == WorkerAnomalySpawnSite{1, 0});
	Passed &= Expect("invalid and already occupied IDs cannot commit another artefact", !Owner.FinishSpawn(*Retry, WorkerObjectLifetime{3, 0}) &&
		!Owner.FinishSpawn(*Retry, FirstZone) && Owner.FinishSpawn(*Unrelated, Item) && !Owner.FinishSpawn(*Retry, Item) &&
		Owner.Status(FirstZone) == WorkerAnomalyZoneStatus{1, 1, 0});
	Passed &= Expect("a live artefact ID cannot also register a zone", !Owner.RegisterZone(Item, MakeDefinition(), 0));
	Passed &= Expect("successful completion consumes a slot once and transfers its occupancy to the live artefact",
		Owner.FinishSpawn(*Retry, OtherItem) && !Owner.FinishSpawn(*Retry, OtherItem) && !Owner.PendingSite(*Retry) &&
		!Owner.ReserveSpawn(FirstZone, 0) && Owner.Status(FirstZone) == WorkerAnomalyZoneStatus{1, 0, 1});
	Passed &= Expect("successful pickup releases only that artefact once", Owner.ReleaseArtefact(OtherItem) && !Owner.ReleaseArtefact(OtherItem) &&
		!Owner.FindArtefact(OtherItem) && Owner.FindArtefact(Item) == WorkerAnomalyArtefact{SecondZone, {1, 0}});
	return Passed;
}

bool CheckRegistryReuse()
{
	Fixture Map;
	auto& Owner = Map.Anomalies;
	const auto OldZone = Map.Spawn(7);
	if (!Expect("register an original zone life", Owner.RegisterZone(OldZone, MakeDefinition(), 0)))
	{
		return false;
	}
	const auto Pending = Owner.ReserveSpawn(OldZone, 0);
	const auto FirstSlot = Owner.ReserveSpawn(OldZone, 1);
	const auto OldItem = Map.Spawn(8);
	if (!Expect("original zone has a pending slot and a live artefact", Pending && FirstSlot && Owner.FinishSpawn(*FirstSlot, OldItem)))
	{
		return false;
	}
	Map.Destroy(OldZone);
	const auto NewZone = Map.Spawn(7);
	bool Passed = Expect("zone retirement removes pending and live associations without removing the item from the registry",
		!Owner.Status(OldZone) && !Owner.PendingSite(*Pending) && !Owner.FindArtefact(OldItem) && Map.Registry.IsCurrent(OldItem.Id, OldItem.Birth));
	if (!Expect("a reused zone ID registers a fresh life", Owner.RegisterZone(NewZone, MakeDefinition(), 1)))
	{
		return false;
	}
	Map.Destroy(OldZone);
	Passed &= Expect("a delayed retirement and layer update cannot touch the replacement zone", !Owner.SetActiveLayer(OldZone, 2) &&
		Owner.Status(NewZone) == WorkerAnomalyZoneStatus{1, 0, 0});
	Map.Destroy(OldItem);
	const auto NewItem = Map.Spawn(8);
	const auto Slot = Owner.ReserveSpawn(NewZone, 0);
	if (!Expect("a delayed receipt cannot claim a reused item ID for an old zone", Slot && !Owner.FinishSpawn(*Pending, NewItem) &&
		Owner.FinishSpawn(*Slot, NewItem)))
	{
		return false;
	}
	Map.Destroy(OldItem);
	Passed &= Expect("a delayed pickup or destruction does not remove a replacement item's occupancy", !Owner.ReleaseArtefact(OldItem) &&
		Owner.FindArtefact(NewItem) == WorkerAnomalyArtefact{NewZone, {1, 0}} && Owner.Status(NewZone) == WorkerAnomalyZoneStatus{1, 0, 1});
	Map.Destroy(NewItem);
	Passed &= Expect("destruction releases the live slot without fabricating a pickup", Owner.Status(NewZone) == WorkerAnomalyZoneStatus{1, 0, 0});
	const auto BeforeClear = Owner.ReserveSpawn(NewZone, 0);
	Owner.Clear();
	Passed &= Expect("clearing the map drops pending requests and zone definitions", BeforeClear && !Owner.Status(NewZone) &&
		!Owner.FindDefinition(NewZone) && !Owner.PendingSite(*BeforeClear));
	if (!Expect("a cleared owner can register a zone again", Owner.RegisterZone(NewZone, MakeDefinition(), 1)))
	{
		return false;
	}
	const auto AfterClear = Owner.ReserveSpawn(NewZone, 0);
	Passed &= Expect("resetting the owner cannot let a former slot acknowledge a new spawn",
		BeforeClear && AfterClear && !Owner.FinishSpawn(*BeforeClear, Map.Spawn(9)) && Owner.PendingSite(*AfterClear).has_value());
	return Passed;
}
}

int main()
{
	bool Passed = CheckLayers();
	Passed &= CheckSpawnResults();
	Passed &= CheckRegistryReuse();
	return Passed ? 0 : 1;
}
