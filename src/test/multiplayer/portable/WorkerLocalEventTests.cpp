#include "../../../xrGame/Multiplayer/WorkerLocalEvents.h"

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
}

bool Run()
{
	bool Passed = CheckDecoding();
	Passed &= CheckTickSnapshots();
	Passed &= CheckWeaponState();
	Passed &= CheckQueueLimits();
	if (Passed)
	{
		std::puts("Worker local event checks passed");
	}
	return Passed;
}
}
