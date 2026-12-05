#include "../../../xrGame/Multiplayer/AuthoredAnomalyTypes.h"
#include "../../../xrGame/Multiplayer/WorkerAnomalyRecovery.h"
#include "../../../xrGame/Multiplayer/WorkerBoundary.h"
#include "../../../xrGame/Multiplayer/WorkerEmissionScheduler.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerLocalEvents.h"

#include <cstdio>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;
template <class T> using List = std::vector<T>;
template <class K, class V> using Table = std::unordered_map<K, V>;
template <class K, class V> using Fields = std::map<K, V>;
using Definition = AuthoredAnomaly::Definition<std::string, List>;
using State = WorkerAnomalyState<Definition, Table>;
using Plan = WorkerAnomalyRecoveryPlan<List, Fields>;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckBoundary()
{
	using namespace std::chrono;
	constexpr WorkerFixedTickDriver::TimePoint Start{};
	WorkerFixedTickDriver Driver(Start);
	auto Scheduler = WorkerEmissionScheduler::Start(0, {1, 1}, {1, 1}, {1, 1, 1}, 9).value();
	WorkerLocalEvents Events;
	List<u64> Applied;
	List<u64> QueuedAt;
	const auto Advance = [&](milliseconds Time, bool Paused = false) {
		return Driver.Advance(Start + Time, Paused, [&](u64 Tick) {
			return RunWorkerBoundary([&] {
				const auto Batch = Events.TakeBatch(WorkerLocalEventLane::World);
				return Batch && ApplyWorkerWorldBatch(*Batch, [](const auto&) {}, [] { return true; }, [&](const auto&) {
					Applied.push_back(Tick);
					return true;
				});
			}, [] {}, [] {}, [] {}, [&] {
				const auto Recovery = Scheduler.Advance(Tick, Tick * 1000, Tick <= 1 || Tick >= 8 ? 0 : 7, [] { return 7; });
				if (Recovery)
				{
					QueuedAt.push_back(Tick);
					return Events.PushEmissionRecovery(*Recovery).has_value();
				}
				return true;
			});
		}, [](u64) { return true; }, [](u64) { return true; }, [](u64, u32) { return true; },
			[](u64) { return true; }, [](u64) { return true; }, [](u64) { return true; }, [](u64) {});
	};
	bool Passed = Expect("catch-up detects recovery but leaves its world event for the next boundary", Advance(80ms) &&
		QueuedAt == List<u64>{4} && Applied.empty());
	Passed &= Expect("paused wall time leaves the queued recovery pending", Advance(1s, true) && Advance(2s) && Applied.empty());
	Passed &= Expect("the first resumed tick applies the refresh once while its weather still plays", Advance(2080ms) &&
		QueuedAt == List<u64>{4} && Applied == List<u64>{5});
	Passed &= Expect("a repeated recovery receipt cannot enqueue another marker", Events.PushEmissionRecovery(1).has_value() && Advance(2100ms) &&
		Applied == List<u64>{5});

	auto EarlyPlayback = WorkerEmissionScheduler::Start(0, {1, 1}, {1, 1}, {1, 1, 1}, 8).value();
	(void)EarlyPlayback.Advance(1, 1000, 0, [] { return 5; });
	(void)EarlyPlayback.Advance(2, 2000, 0, [] { return 0; });
	(void)EarlyPlayback.Advance(3, 3000, 0, [] { return 0; });
	Passed &= Expect("early weather expiry does not hide completion when the scheduler rearms", EarlyPlayback.Advance(4, 4000, 0, [] { return 0; }) == 1 &&
		!EarlyPlayback.Advance(4, 4000, 0, [] { return 0; }));
	(void)EarlyPlayback.Advance(5, 5000, 0, [] { return 9; });
	Passed &= Expect("a later emission receives its own recovery marker", EarlyPlayback.Advance(8, 8000, 9, [] { return 0; }) == 5);

	WorkerLocalEvents Full(1);
	constexpr u8 ZoneState[]{u8(M_EVENT), 0, 0, 0, 0, 0, u8(GE_ZONE_STATE_CHANGE), 0, 1, 0, 1};
	Passed &= Expect("recovery consumes a shared queue slot and overflow prevents all queued world mutations",
		Full.Push(ZoneState) && Full.PushEmissionRecovery(1) == std::unexpected(WorkerLocalError::Overflow) &&
		Full.TakeBatch(WorkerLocalEventLane::World) == std::unexpected(WorkerLocalError::Overflow));
	WorkerLocalEvents Ordered;
	const auto Before = Ordered.Register(1);
	const bool Accepted = Ordered.Push(ZoneState) && Ordered.PushEmissionRecovery(3) &&
		Ordered.PushEmissionRecovery(2) && Ordered.Push(ZoneState);
	const auto World = Ordered.TakeBatch(WorkerLocalEventLane::World);
	const auto Combat = Ordered.TakeBatch(WorkerLocalEventLane::Combat);
	Passed &= Expect("the internal marker stays in FIFO order in the world lane with the end tick's registry watermark", Accepted && Combat &&
		Combat->empty() && World && World->size() == 3 && (*World)[0].Command.Action == WorkerLocalAction::ZoneState &&
		(*World)[1].Command.Action == WorkerLocalAction::EmissionRecovery && (*World)[1].Emission == 3 &&
		(*World)[1].RegistryWatermark == Before && (*World)[2].Command.Action == WorkerLocalAction::ZoneState);
	if (!World)
	{
		return false;
	}
	List<u32> Order;
	const auto Apply = [&](const auto&) { Order.push_back(1); };
	const auto Reconcile = [&] { Order.push_back(2); return true; };
	const auto Refresh = [&](const auto&) { Order.push_back(3); return true; };
	Passed &= Expect("recovery samples after all ordinary world events and their live reconciliation", ApplyWorkerWorldBatch(*World, Apply, Reconcile, Refresh) &&
		Order == List<u32>{1, 1, 2, 3});
	Order.clear();
	Passed &= Expect("recovery stays unapplied if ordinary world reconciliation rejects the boundary",
		!ApplyWorkerWorldBatch(*World, Apply, [] { return false; }, Refresh) && Order == List<u32>{1, 1});
	return Passed;
}

Definition MakeZone()
{
	Definition Zone;
	Zone.Layers.resize(2);
	Zone.Layers[0].Fields = {"disabled", "old", "shared"};
	Zone.Layers[1].Fields = {"fresh", "shared"};
	Zone.Layers[1].Mines = {"mine"};
	Zone.Layers[1].Artefacts = {{"never", 0}, {"af", 2}};
	Zone.Layers[1].Patrols = {"way"};
	Zone.Layers[1].MaxArtefacts = 3;
	Zone.Layers[1].RespawnTries = 2;
	return Zone;
}

bool CheckRefreshPlanAndSpawns()
{
	State Owner;
	constexpr WorkerObjectLifetime Eligible{3, 1};
	constexpr WorkerObjectLifetime FreshZone{6, 3};
	auto Other = MakeZone();
	Other.Layers[0].Fields = {"old", "unrelated"};
	if (!Owner.RegisterZone(Eligible, MakeZone(), 0) || !Owner.RegisterZone(FreshZone, std::move(Other), 0))
	{
		return false;
	}
	const auto PickLast = [](u32 Count) { return Count - 1; };
	const auto WasPresent = [Eligible](WorkerObjectLifetime Life) { return Life == Eligible; };
	const auto Recovery = PlanWorkerAnomalyRecovery<Plan>(Owner, WasPresent, PickLast, 8);
	bool Passed = Expect("refresh plans one active layer and the authored attempt budget for the eligible zone", Recovery &&
		Recovery->Spawns.size() == 2 && Recovery->Spawns[0].Section == "af" && Recovery->Spawns[1].Patrol == 0 &&
		Owner.Status(Eligible) == WorkerAnomalyZoneStatus{0, 0, 0});
	if (!Recovery)
	{
		return false;
	}
	Passed &= Expect("field selection preserves shared active fields and excludes fields exclusive to a later zone",
		Recovery->Fields == Fields<xr_string_view, bool>{{"disabled", false}, {"fresh", true}, {"mine", true}, {"old", true}, {"shared", true}});
	Passed &= Expect("exceeding the spawn budget rejects the plan before changing the active layer",
		!PlanWorkerAnomalyRecovery<Plan>(Owner, WasPresent, PickLast, 1) && Owner.Status(Eligible) == WorkerAnomalyZoneStatus{0, 0, 0});
	Passed &= Expect("the chosen layer can commit before reserving its patrols", Owner.SetActiveLayer(Eligible, 1));
	constexpr WorkerObjectLifetime Item{12, 4};
	u32 Attempts = 0;
	bool Reconciled = false;
	const bool Applied = ApplyWorkerRecoverySpawns(*Recovery, Owner,
		[&](const WorkerRecoverySpawn& Request) -> std::optional<WorkerObjectLifetime> {
			++Attempts;
			return Attempts == 1 && Request.Zone == Eligible ? std::optional(Item) : std::nullopt;
		}, [&] {
			Reconciled = true;
			return !Owner.FindArtefact(Item) && Owner.Status(Eligible) == WorkerAnomalyZoneStatus{1, 1, 0};
		}, [&](WorkerObjectLifetime Life) { return Reconciled && Life == Item; });
	Passed &= Expect("a rejected spawn frees its slot and a materialized item is recorded after reconciliation", Applied && Attempts == 2 &&
		Owner.FindArtefact(Item) == WorkerAnomalyArtefact{Eligible, {1, 0}} && Owner.Status(Eligible) == WorkerAnomalyZoneStatus{1, 0, 1});
	const auto Next = PlanWorkerAnomalyRecovery<Plan>(Owner, WasPresent, PickLast, 8);
	if (!Next)
	{
		return false;
	}
	Passed &= Expect("failed reconciliation releases pending slots without crediting a live artefact", !ApplyWorkerRecoverySpawns(*Next, Owner,
		[Id = u16{20}](const auto&) mutable { return std::optional(WorkerObjectLifetime{Id++, 5}); }, [] { return false; }, [](auto) { return true; }) &&
		Owner.Status(Eligible) == WorkerAnomalyZoneStatus{1, 0, 1});
	const auto Pending = Owner.ReserveSpawn(Eligible, 0);
	const auto WithPending = PlanWorkerAnomalyRecovery<Plan>(Owner, WasPresent, PickLast, 8);
	Passed &= Expect("same-layer pending and live artefacts both count against the cap", Pending && WithPending && WithPending->Spawns.size() == 1);
	const auto FullSlot = Owner.ReserveSpawn(Eligible, 0);
	const auto WithFullZone = PlanWorkerAnomalyRecovery<Plan>(Owner, WasPresent, PickLast, 8);
	Passed &= Expect("a full zone still refreshes its fields without planning spawns",
		FullSlot && WithFullZone && WithFullZone->Spawns.empty() && WithFullZone->Fields.at("fresh"));
	if (!FullSlot || !Owner.FinishSpawn(*FullSlot, std::nullopt))
	{
		return false;
	}
	Passed &= Expect("a missing or replaced live receipt clears its reservation", !ApplyWorkerRecoverySpawns(*Next, Owner,
		[](const auto&) { return std::optional(WorkerObjectLifetime{30, 5}); }, [] { return true; },
		[](auto Life) { return Life == WorkerObjectLifetime{30, 6}; }) &&
		Owner.Status(Eligible) == WorkerAnomalyZoneStatus{1, 1, 1});
	Passed &= Expect("pickup frees capacity for later emissions", Owner.ReleaseArtefact(Item));
	Owner.RetireObject(Eligible);
	constexpr WorkerObjectLifetime Replacement{Eligible.Id, 7};
	Passed &= Expect("a replacement can register under the retired zone's numeric ID", Owner.RegisterZone(Replacement, MakeZone(), 1));
	Passed &= Expect("a reused zone ID cannot materialize the spawns of an already-built plan", ApplyWorkerRecoverySpawns(*Recovery, Owner,
		[&](const auto&) { ++Attempts; return std::optional(Item); }, [] { return false; }, [](auto) { return true; }) && Attempts == 2);
	return Passed;
}
}

int main()
{
	bool Passed = CheckBoundary();
	Passed &= CheckRefreshPlanAndSpawns();
	return Passed ? 0 : 1;
}
