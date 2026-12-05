#include "../../../xrGame/Multiplayer/WorkerLocalEvents.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"

#include <array>
#include <cstdio>

namespace WorkerLocalEventTests
{
namespace
{
using namespace Multiplayer;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

std::vector<u8> Event(u16 Type, u16 Target, xr_span<const u8> Body = {})
{
	std::vector<u8> Bytes{u8(M_EVENT), 0, 0x78, 0x56, 0x34, 0x12,
		u8(Type), u8(Type >> 8), u8(Target), u8(Target >> 8)};
	Bytes.insert(Bytes.end(), Body.begin(), Body.end());
	return Bytes;
}

std::vector<u8> Spawn(u16 Parent = u16(-1), u16 Id = u16(-1), u8 Flags = u8(M_SPAWN_VERSION))
{
	std::vector<u8> Bytes{u8(M_SPAWN), 0, 'b', 'a', 'n', 'd', 'a', 'g', 'e', 0, 0};
	// Current generic spawn header with a two-byte class payload.
	const std::array<u8, 50> Header = [=] {
		std::array<u8, 50> Data{};
		Data[28] = u8(Id);
		Data[29] = u8(Id >> 8);
		Data[30] = u8(Parent);
		Data[31] = u8(Parent >> 8);
		Data[32] = Data[33] = 0xff;
		Data[34] = Flags;
		Data[36] = 135; // Current version with the word-sized client data length.
		Data[46] = 4; // State chunk size includes its size field.
		Data[48] = 0x42;
		return Data;
	}();
	Bytes.insert(Bytes.end(), Header.begin(), Header.end());
	return Bytes;
}

bool CheckDecoding()
{
	const std::array<u8, 2> Item{0x34, 0x12};
	const std::array<u8, 3> QuietDrop{0x34, 0x12, 1};
	const std::array<u8, 1> State{4};
	const auto Take = DecodeWorkerLocalEvent(Event(GE_OWNERSHIP_TAKE, 0x4321, Item));
	const auto Forced = DecodeWorkerLocalEvent(Event(GE_OWNERSHIP_TAKE_MP_FORCED, 7, Item));
	const auto Drop = DecodeWorkerLocalEvent(Event(GE_OWNERSHIP_REJECT, 7, Item));
	const auto BeforeDestroy = DecodeWorkerLocalEvent(Event(GE_OWNERSHIP_REJECT, 7, QuietDrop));
	const auto Destroy = DecodeWorkerLocalEvent(Event(GE_DESTROY, 7));
	const auto Zone = DecodeWorkerLocalEvent(Event(GE_ZONE_STATE_CHANGE, 9, State));
	const auto Spawned = DecodeWorkerLocalEvent(Spawn());

	bool Passed = Expect("decode ownership events and keep the drop flag",
		Take && Take->Action == WorkerLocalAction::Take && Take->Target == 0x4321 && Take->Item == 0x1234 &&
		Forced && Forced->Action == WorkerLocalAction::ForcedTake &&
		Drop && Drop->Action == WorkerLocalAction::Drop && Drop->Value == 0 &&
		BeforeDestroy && BeforeDestroy->Action == WorkerLocalAction::Drop && BeforeDestroy->Value == 1);
	Passed &= Expect("decode native destroy, zone, and spawn commands", Destroy && Destroy->Action == WorkerLocalAction::Destroy &&
		Zone && Zone->Action == WorkerLocalAction::ZoneState && Zone->Target == 9 && Zone->Value == 4 &&
		Spawned && Spawned->Action == WorkerLocalAction::Spawn && Spawned->Target == u16(-1));
	const auto SpawnWithParent = DecodeWorkerLocalEvent(Spawn(0x1234));
	Passed &= Expect("a queued spawn retains the parent identity from the generic spawn header",
		SpawnWithParent && SpawnWithParent->Target == 0x1234);
	Passed &= Expect("an unrelated peer or inventory UI message cannot enter the local lifecycle queue",
		DecodeWorkerLocalEvent(Event(GE_INV_ACTION, 7)) == std::unexpected(WorkerLocalError::Unsupported) &&
		DecodeWorkerLocalEvent(std::array<u8, 2>{u8(M_CHAT), 0}) == std::unexpected(WorkerLocalError::Unsupported));

	auto Truncated = Spawn();
	Truncated.pop_back();
	const std::array<u8, 3> BadDrop{1, 0, 2};
	Passed &= Expect("reject truncated and ambiguous payloads before applying an event",
		DecodeWorkerLocalEvent(Event(GE_OWNERSHIP_TAKE, 7)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Event(GE_DESTROY, 7, Item)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Event(GE_OWNERSHIP_REJECT, 7, BadDrop)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Event(GE_DESTROY, u16(-1))) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Event(GE_ZONE_STATE_CHANGE, 9)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Truncated) == std::unexpected(WorkerLocalError::Malformed));
	Passed &= Expect("only the server registry may assign a local spawn an ID or a player role",
		DecodeWorkerLocalEvent(Spawn(u16(-1), 42)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Spawn(u16(-1), u16(-1), u8(M_SPAWN_VERSION | M_SPAWN_OBJECT_ASPLAYER))) ==
			std::unexpected(WorkerLocalError::Malformed));
	return Passed;
}

bool CheckTickSnapshots()
{
	WorkerLocalEvents Queue;
	Queue.Register(10);
	Queue.Register(11);
	auto Bytes = Spawn();
	const auto Original = Bytes;
	const auto First = Queue.Push(Bytes);
	const auto Second = Queue.Push(Event(GE_DESTROY, 10));
	Bytes[2] = 0;
	const auto Tick = Queue.TakeBatch(WorkerLocalEventLane::World);
	if (!Expect("one FIFO snapshot owns the submitted bytes until the next authoritative tick",
		First && Second && Tick && Tick->size() == 2 && (*Tick)[0].PacketBytes == Original &&
		(*Tick)[1].Command.Action == WorkerLocalAction::Destroy))
	{
		return false;
	}

	const u64 Watermark = (*Tick)[1].RegistryWatermark;
	Queue.Register(11);
	bool Passed = Expect("an existing target is current, an unavailable ID is not a target, and duplicate registration is harmless",
		Queue.IsCurrent(10, Watermark) && Queue.IsCurrent(11, Watermark) && !Queue.IsCurrent(12, Watermark));
	Queue.Retire(10);
	Queue.Register(10);
	Queue.Register(12);
	Passed &= Expect("an event cannot address a recycled ID or an entity registered after enqueue",
		!Queue.IsCurrent(10, Watermark) && !Queue.IsCurrent(12, Watermark) && Queue.IsCurrent(11, Watermark));
	const auto FollowUp = Queue.Push(Event(GE_DESTROY, 10));
	const auto Next = Queue.TakeBatch(WorkerLocalEventLane::World);
	Passed &= Expect("new emissions wait for the next snapshot and can use the new entity generation",
		FollowUp && Tick->size() == 2 && Next && Next->size() == 1 &&
		Queue.IsCurrent(10, Next->front().RegistryWatermark));
	return Passed;
}

bool CheckWeaponState()
{
	constexpr u16 Weapon = 42;
	const std::array<u8, 1> FirstState{1};
	const std::array<u8, 1> SecondState{2};
	const std::array<u8, 2> TrailingByte{1, 0};
	const auto First = Event(GE_WPN_STATE_CHANGE, Weapon, FirstState);
	const auto Second = Event(GE_WPN_STATE_CHANGE, Weapon, SecondState);

	bool Passed = Expect("a weapon state event must contain exactly one state byte and a target",
		DecodeWorkerLocalEvent(Event(GE_WPN_STATE_CHANGE, Weapon)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Event(GE_WPN_STATE_CHANGE, Weapon, TrailingByte)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Event(GE_WPN_STATE_CHANGE, u16(-1), FirstState)) == std::unexpected(WorkerLocalError::Malformed));

	WorkerLocalEvents Queue;
	Queue.Register(Weapon);
	const auto QueuedFirst = Queue.Push(First);
	const auto QueuedSecond = Queue.Push(Second);
	const auto Batch = Queue.TakeBatch(WorkerLocalEventLane::World);
	if (!Expect("dispatch weapon state requests in order on the authoritative tick",
		QueuedFirst && QueuedSecond && Batch && Batch->size() == 2 &&
		Batch->front().Command.Target == Weapon && Batch->front().Command.Value == FirstState.front() &&
		Batch->back().Command.Target == Weapon && Batch->back().Command.Value == SecondState.front() &&
		Batch->front().Command.Action == WorkerLocalAction::WeaponState &&
		Batch->back().Command.Action == WorkerLocalAction::WeaponState))
	{
		return false;
	}

	Queue.Retire(Weapon);
	Queue.Register(Weapon);
	Passed &= Expect("a weapon state request cannot affect a weapon reusing the target ID",
		!Queue.IsCurrent(Weapon, Batch->front().RegistryWatermark) &&
		!Queue.IsCurrent(Weapon, Batch->back().RegistryWatermark));
	return Passed;
}

bool CheckQueueLimits()
{
	WorkerLocalEvents Count(1, 1024);
	const auto Destroy = Event(GE_DESTROY, 1);
	bool Passed = Expect("overflow reports a terminal error before partial tick execution",
		Count.Push(Destroy) && Count.Push(Destroy) == std::unexpected(WorkerLocalError::Overflow) &&
		Count.TakeBatch(WorkerLocalEventLane::World) == std::unexpected(WorkerLocalError::Overflow));

	WorkerLocalEvents Bytes(4, Spawn().size());
	Passed &= Expect("the byte budget accounts for copied spawn payloads", Bytes.Push(Spawn()) &&
		Bytes.Push(Spawn()) == std::unexpected(WorkerLocalError::Overflow));
	WorkerLocalEvents Retry(1, 0);
	Passed &= Expect("rejecting an invalid event leaves room for a valid event on the tick",
		Retry.Push(Event(GE_OWNERSHIP_TAKE, 1)) == std::unexpected(WorkerLocalError::Malformed) &&
		Retry.Push(Destroy) && Retry.TakeBatch(WorkerLocalEventLane::World).value().size() == 1 && Retry.Push(Destroy));
	WorkerLocalEvents Closed;
	const auto Accepted = Closed.Push(Destroy);
	Closed.Close();
	Passed &= Expect("shutdown discards pending emissions and rejects new ones", Accepted &&
		Closed.Push(Destroy) == std::unexpected(WorkerLocalError::Closed) &&
		Closed.TakeBatch(WorkerLocalEventLane::World) == std::unexpected(WorkerLocalError::Closed));
	return Passed;
}
using namespace std::chrono_literals;
constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr u16 WeaponId = 18;
constexpr u16 ZoneId = 23;
constexpr std::array<u8, 1> WeaponState{2};
constexpr std::array<u8, 1> LaterWeaponState{7};
constexpr std::array<u8, 1> ZoneState{4};

struct WorldView
{
	u64 Tick = 0;
	bool WeaponPresent = false;
	u8 Weapon = 0;
	u8 Zone = 0;

	bool operator==(const WorldView&) const = default;
};

class BoundaryFixture
{
public:
	explicit BoundaryFixture(std::size_t Capacity = 256) : Queue(Capacity) { Queue.Register(ZoneId); }

	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused = false)
	{
		const auto NoOp = [](u64) { return true; };
		return Driver.Advance(Now, Paused, [this](u64 Tick) {
			Boundaries.push_back(Tick);
			OutsideActivePhase &= !Driver.Authority().ActivePhasedTick();
			return RunWorkerMapBoundary([this] { return ApplyWorld(); }, [this, Tick] {
				ApplyRules(Tick);
			}, [this] {
				++RuleReconciliations;
				if (FailRuleReconciliation)
				{
					return false;
				}
				Live = Registry;
				if (OverflowAfterRules)
				{
					EmitZoneEvents();
				}
				return true;
			}, [this] {
				const auto Status = Queue.Status();
				if (!Status)
				{
					Error = Status.error();
				}
				return Status.has_value();
			});
		}, [this](u64 Tick) {
			Live.Tick = Tick;
			Scheduled.push_back(Live);
			return true;
		}, NoOp, [this](u64 Tick, u32 Substep) {
			if (Substep == 1)
			{
				Physics.push_back({Tick, Live.WeaponPresent, Live.Weapon, Live.Zone});
			}
			return true;
		}, NoOp, [this](u64 Tick) {
			if (QueueFollowUps && Tick == 1)
			{
				return Queue.Push(Event(GE_WPN_STATE_CHANGE, WeaponId, LaterWeaponState)).has_value();
			}
			if (QueueFollowUps && Tick == 2)
			{
				return Queue.Push(Event(GE_DESTROY, WeaponId)).has_value();
			}
			return true;
		}, [this](u64 Tick) {
			return DrainWorkerLocalBatch(WorkerLocalEventLane::Combat, [this](auto Access) { return Access(Queue); },
				[&](xr_span<const WorkerLocalEvent> Batch) {
					for (const auto& Entry : Batch)
					{
						CombatTicks.push_back(Tick);
						CombatActions.push_back(Entry.Command.Action);
					}
				}).has_value();
		}, [this](u64) { Published.push_back(Live); });
	}

	WorkerFixedTickDriver Driver{Start};
	WorkerLocalEvents Queue;
	std::vector<u64> Boundaries;
	std::vector<u64> CombatTicks;
	std::vector<WorkerLocalAction> CombatActions;
	std::vector<WorldView> RuleViews;
	std::vector<WorldView> Scheduled;
	std::vector<WorldView> Physics;
	std::vector<WorldView> Published;
	std::optional<WorkerLocalError> Error;
	int Reconciliations = 0;
	int RuleReconciliations = 0;
	bool OutsideActivePhase = true;
	bool QueueFollowUps = false;
	bool FailReconciliation = false;
	bool OverflowDuringReconciliation = false;
	bool QueueFromRules = false;
	bool FailRuleReconciliation = false;
	bool OverflowDuringRules = false;
	bool OverflowAfterRules = false;

private:
	void EmitZoneEvents()
	{
		(void)Queue.Push(Event(GE_ZONE_STATE_CHANGE, ZoneId, ZoneState));
		(void)Queue.Push(Event(GE_ZONE_STATE_CHANGE, ZoneId, ZoneState));
	}

	bool ApplyWorld()
	{
		bool Reconciled = true;
		const auto Result = DrainWorkerLocalBatch(WorkerLocalEventLane::World, [this](auto Access) { return Access(Queue); },
			[&](xr_span<const WorkerLocalEvent> Batch) {
				for (const auto& Entry : Batch)
				{
					Apply(Entry);
				}
				if (!Batch.empty())
				{
					Reconciled = Reconcile();
				}
			});
		if (!Result)
		{
			Error = Result.error();
		}
		return Result.has_value() && Reconciled;
	}

	void ApplyRules(u64 Tick)
	{
		RuleViews.push_back({Tick, Live.WeaponPresent, Live.Weapon, Live.Zone});
		if (QueueFromRules && Tick == 1)
		{
			Registry.Zone = 8;
			(void)Queue.Push(Event(GE_ZONE_STATE_CHANGE, ZoneId, ZoneState));
			constexpr std::array<u8, 6> DeathBody{u8(ZoneId), 0, 0, 0, 0, 0};
			(void)Queue.Push(Event(GE_DIE, ZoneId, DeathBody));
		}
		if (OverflowDuringRules)
		{
			EmitZoneEvents();
		}
	}

	void Apply(const WorkerLocalEvent& Entry)
	{
		const auto& Command = Entry.Command;
		if (Command.Action == WorkerLocalAction::Spawn)
		{
			Queue.Register(WeaponId);
			Registry.WeaponPresent = true;
			Registry.Weapon = 0;
			if (QueueFollowUps)
			{
				(void)Queue.Push(Event(GE_WPN_STATE_CHANGE, WeaponId, WeaponState));
			}
		}
		else if (Queue.IsCurrent(Command.Target, Entry.RegistryWatermark))
		{
			switch (Command.Action)
			{
			case WorkerLocalAction::Destroy:
				Queue.Retire(Command.Target);
				Registry.WeaponPresent = false;
				Registry.Weapon = 0;
				break;
			case WorkerLocalAction::WeaponState: Registry.Weapon = Command.Value; break;
			case WorkerLocalAction::ZoneState: Registry.Zone = Command.Value; break;
			default: break;
			}
		}
	}

	bool Reconcile()
	{
		++Reconciliations;
		if (FailReconciliation)
		{
			return false;
		}
		Live = Registry;
		if (QueueFollowUps && Reconciliations == 1)
		{
			(void)Queue.Push(Event(GE_ZONE_STATE_CHANGE, ZoneId, ZoneState));
		}
		if (OverflowDuringReconciliation)
		{
			(void)Queue.Push(Event(GE_WPN_STATE_CHANGE, WeaponId, WeaponState));
			(void)Queue.Push(Event(GE_WPN_STATE_CHANGE, WeaponId, WeaponState));
		}
		return true;
	}

	WorldView Registry;
	WorldView Live;
};

bool CheckFixedTickBoundary()
{
	BoundaryFixture Host;
	Host.QueueFollowUps = true;
	Host.Queue.Register(WeaponId);
	constexpr std::array<u8, 1> StaleState{9};
	constexpr std::array<u8, 6> DeathBody{u8(ZoneId), 0, 0, 0, 0, 0};
	const bool Queued = Host.Queue.Push(Spawn()) && Host.Queue.Push(Event(GE_WPN_STATE_CHANGE, WeaponId, StaleState)) &&
		Host.Queue.Push(Event(GE_DIE, ZoneId, DeathBody));
	Host.Queue.Retire(WeaponId);

	bool Passed = Expect("sub-tick frames and pauses leave pending world events untouched",
		Queued && Host.Advance(Start + 19ms).has_value() && Host.Advance(Start + 1s, true).has_value() &&
		Host.Advance(Start + 2s).has_value() && Host.Boundaries.empty() && Host.RuleViews.empty() &&
		Host.Reconciliations == 0 && Host.Published.empty());
	const std::vector<WorldView> Expected{{1, true, 0, 0}, {2, true, 7, 4}, {3, false, 0, 4}, {4, false, 0, 4}};
	Passed &= Expect("catch-up applies each boundary FIFO and reconciles before scheduling and physics",
		Host.Advance(Start + 2080ms) == FixedStepClock::Update{4, 4} && Host.Boundaries == std::vector<u64>{1, 2, 3, 4} &&
		Host.OutsideActivePhase && Host.Reconciliations == 3 && Host.RuleReconciliations == 4 &&
		Host.RuleViews == Expected && Host.Scheduled == Expected && Host.Physics == Expected && Host.Published == Expected);
	Passed &= Expect("a death remains queued for the combat phase",
		Host.CombatTicks == std::vector<u64>{1} && Host.CombatActions == std::vector{WorkerLocalAction::Death});
	return Passed;
}

bool CheckBoundaryFailures()
{
	BoundaryFixture Rejected;
	Rejected.FailReconciliation = true;
	bool Passed = Expect("failed reconciliation after applying a world batch keeps the prior commit and never replays",
		Rejected.Advance(Start + 20ms).has_value() && Rejected.Queue.Push(Spawn()) &&
		!Rejected.Advance(Start + 80ms) && !Rejected.Driver.IsReady() && !Rejected.Advance(Start + 100ms) &&
		Rejected.Boundaries == std::vector<u64>{1, 2} && Rejected.Reconciliations == 1 &&
		Rejected.Scheduled == std::vector<WorldView>{{1, false, 0, 0}} && Rejected.Published == Rejected.Scheduled &&
		Rejected.Driver.CompletedTick() == 1 && Rejected.RuleViews == Rejected.Published);

	BoundaryFixture Overflow(1);
	Overflow.OverflowDuringReconciliation = true;
	Passed &= Expect("overflow during reconciliation aborts the boundary before later phases",
		Overflow.Queue.Push(Spawn()) && !Overflow.Advance(Start + 20ms) && Overflow.Error == WorkerLocalError::Overflow &&
		!Overflow.Driver.IsReady() && Overflow.Reconciliations == 1 && Overflow.RuleViews.empty() &&
		Overflow.Scheduled.empty() && Overflow.Published.empty());

	BoundaryFixture Full(1);
	Passed &= Expect("an overflowed queue stops before applying the first world event",
		Full.Queue.Push(Spawn()) && Full.Queue.Push(Spawn()) == std::unexpected(WorkerLocalError::Overflow) &&
		!Full.Advance(Start + 20ms) && Full.Error == WorkerLocalError::Overflow &&
		!Full.Driver.IsReady() && Full.Reconciliations == 0 && Full.RuleViews.empty() &&
		Full.Scheduled.empty() && Full.Published.empty());
	return Passed;
}
bool CheckRulesOrdering()
{
	const auto Seed = [](BoundaryFixture& Host) {
		Host.QueueFromRules = true;
		constexpr std::array<u8, 1> InitialZoneState{2};
		return Host.Queue.Push(Spawn()) && Host.Queue.Push(Event(GE_ZONE_STATE_CHANGE, ZoneId, InitialZoneState));
	};
	BoundaryFixture Combined;
	BoundaryFixture Partitioned;
	const bool Updates = Seed(Combined) && Seed(Partitioned) && Combined.Advance(Start + 60ms).has_value() &&
		Partitioned.Advance(Start + 20ms).has_value() && Partitioned.Advance(Start + 40ms).has_value() &&
		Partitioned.Advance(Start + 60ms).has_value();

	const std::vector<WorldView> RulesSaw{{1, true, 0, 2}, {2, true, 0, 4}, {3, true, 0, 4}};
	const std::vector<WorldView> Simulated{{1, true, 0, 8}, {2, true, 0, 4}, {3, true, 0, 4}};
	bool Passed = Expect("rules see the reconciled world batch once per due tick across frame partitions",
		Updates && Combined.RuleViews == RulesSaw && Partitioned.RuleViews == RulesSaw);
	Passed &= Expect("direct rule changes reach physics immediately while queued rule events wait for the next boundary",
		Combined.Scheduled == Simulated && Combined.Physics == Simulated && Combined.Published == Simulated &&
		Partitioned.Published == Simulated);
	Passed &= Expect("combat events queued by the rules can resolve in the same tick",
		Combined.CombatTicks == std::vector<u64>{1} && Combined.CombatActions == std::vector{WorkerLocalAction::Death});
	return Passed;
}

bool CheckRulesFailure()
{
	BoundaryFixture Rejected;
	Rejected.FailRuleReconciliation = true;
	bool Passed = Expect("rule reconciliation failure stops the tick before scheduling or publication",
		!Rejected.Advance(Start + 20ms) && Rejected.RuleViews.size() == 1 && Rejected.RuleReconciliations == 1 &&
		Rejected.Scheduled.empty() && Rejected.Published.empty() && !Rejected.Driver.IsReady() &&
		!Rejected.Advance(Start + 40ms) && Rejected.RuleViews.size() == 1);

	BoundaryFixture Overflow(1);
	Overflow.OverflowDuringRules = true;
	Passed &= Expect("rule emissions respect the shared queue budget before later phases run",
		!Overflow.Advance(Start + 20ms) && Overflow.Error == WorkerLocalError::Overflow &&
		!Overflow.Driver.IsReady() && Overflow.RuleViews.size() == 1 && Overflow.Scheduled.empty() && Overflow.Published.empty());

	BoundaryFixture ReconcileOverflow(1);
	ReconcileOverflow.OverflowAfterRules = true;
	Passed &= Expect("queue validation includes events emitted while reconciling rule changes",
		!ReconcileOverflow.Advance(Start + 20ms) && ReconcileOverflow.Error == WorkerLocalError::Overflow &&
		ReconcileOverflow.RuleReconciliations == 1 && ReconcileOverflow.Scheduled.empty() && ReconcileOverflow.Published.empty());
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckDecoding();
	Passed &= CheckTickSnapshots();
	Passed &= CheckWeaponState();
	Passed &= CheckQueueLimits();
	Passed &= CheckFixedTickBoundary();
	Passed &= CheckBoundaryFailures();
	Passed &= CheckRulesOrdering();
	Passed &= CheckRulesFailure();
	if (Passed)
	{
		std::puts("Worker local event checks passed");
	}
	return Passed;
}
}
