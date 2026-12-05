#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "../../xrServerEntities/xrMessages.h"

#include <algorithm>
#include <expected>
#include <unordered_map>
#include <vector>

namespace Multiplayer
{
enum class WorkerLocalAction { Spawn, Take, ForcedTake, Drop, Destroy, ZoneState };
enum class WorkerLocalError { Unsupported, Malformed, Overflow, Closed };
struct WorkerLocalCommand
{
	WorkerLocalAction Action;
	u16 Target;
	u16 Item = u16(-1);
	u8 Value = 0;
};

inline constexpr std::size_t WorkerLocalPacketLimit = 16 * 1024;

namespace WorkerLocalEventEncoding
{
inline u16 ReadWord(xr_span<const u8> Bytes, std::size_t Offset)
{
	return u16(u16(Bytes[Offset]) | (u16(Bytes[Offset + 1]) << 8));
}

inline std::expected<WorkerLocalCommand, WorkerLocalError> DecodeSpawn(xr_span<const u8> Body)
{
	// Local spawns use the current CSE_Abstract::Spawn_Write envelope.
	// Class-specific state stays in the engine's existing spawn reader.
	for (const std::size_t Limit : {std::size_t(64), std::size_t(256)})
	{
		auto End = std::ranges::find(Body, u8(0));
		const auto Size = static_cast<std::size_t>(End - Body.begin());
		if (End == Body.end() || Size >= Limit || (Limit == 64 && Size == 0))
		{
			return std::unexpected(WorkerLocalError::Malformed);
		}
		Body = Body.subspan(Size + 1);
	}

	constexpr std::size_t IdOffset = 2 * sizeof(u8) + 6 * sizeof(float) + sizeof(u16);
	constexpr std::size_t ParentOffset = IdOffset + sizeof(u16);
	constexpr std::size_t FlagsOffset = ParentOffset + 2 * sizeof(u16);
	constexpr std::size_t ClientDataSizeOffset = FlagsOffset + 4 * sizeof(u16);
	constexpr std::size_t ClientDataOffset = ClientDataSizeOffset + sizeof(u16);
	if (Body.size() < ClientDataOffset + 2 * sizeof(u16))
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}

	const u16 Flags = ReadWord(Body, FlagsOffset);
	const u16 Version = ReadWord(Body, FlagsOffset + sizeof(u16));
	const auto StateOffset = ClientDataOffset + ReadWord(Body, ClientDataSizeOffset) + sizeof(u16);
	if (ReadWord(Body, IdOffset) != u16(-1) || !(Flags & M_SPAWN_VERSION) ||
		(Flags & (M_SPAWN_OBJECT_ASPLAYER | M_SPAWN_OBJECT_PHANTOM)) || Version <= 120 ||
		StateOffset + sizeof(u16) >= Body.size() || ReadWord(Body, StateOffset) != Body.size() - StateOffset)
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}
	return WorkerLocalCommand{WorkerLocalAction::Spawn, ReadWord(Body, ParentOffset)};
}
}

inline std::expected<WorkerLocalCommand, WorkerLocalError> DecodeWorkerLocalEvent(xr_span<const u8> Bytes)
{
	using namespace WorkerLocalEventEncoding;
	constexpr std::size_t EventOffset = sizeof(u16) + sizeof(u32);
	constexpr std::size_t TargetOffset = EventOffset + sizeof(u16);
	constexpr std::size_t EventHeader = TargetOffset + sizeof(u16);
	if (Bytes.size() < sizeof(u16) || Bytes.size() >= WorkerLocalPacketLimit)
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}
	const u16 Message = ReadWord(Bytes, 0);
	if (Message == M_SPAWN)
	{
		return DecodeSpawn(Bytes.subspan(sizeof(u16)));
	}
	if (Message != M_EVENT)
	{
		return std::unexpected(WorkerLocalError::Unsupported);
	}
	if (Bytes.size() < EventHeader)
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}

	using enum WorkerLocalAction;
	const u16 Type = ReadWord(Bytes, EventOffset);
	const u16 Target = ReadWord(Bytes, TargetOffset);
	const auto Body = Bytes.subspan(EventHeader);
	if (Target == u16(-1))
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}

	switch (Type)
	{
	case GE_OWNERSHIP_TAKE:
	case GE_OWNERSHIP_TAKE_MP_FORCED:
	case GE_OWNERSHIP_REJECT:
	{
		const bool DropEvent = Type == GE_OWNERSHIP_REJECT;
		const bool HasFlag = DropEvent && Body.size() == sizeof(u16) + sizeof(u8);
		if (Body.size() != sizeof(u16) && !HasFlag)
		{
			return std::unexpected(WorkerLocalError::Malformed);
		}
		const u8 Value = HasFlag ? Body.back() : 0;
		const u16 Item = ReadWord(Body, 0);
		if (Item == u16(-1) || Item == Target || Value > 1)
		{
			return std::unexpected(WorkerLocalError::Malformed);
		}
		const auto Action = DropEvent ? Drop : (Type == GE_OWNERSHIP_TAKE ? Take : ForcedTake);
		return WorkerLocalCommand{Action, Target, Item, Value};
	}
	case GE_DESTROY:
		if (Body.empty())
		{
			return WorkerLocalCommand{Destroy, Target};
		}
		break;
	case GE_ZONE_STATE_CHANGE:
		if (Body.size() == sizeof(u8))
		{
			return WorkerLocalCommand{ZoneState, Target, u16(-1), Body.front()};
		}
		break;
	default:
		return std::unexpected(WorkerLocalError::Unsupported);
	}
	return std::unexpected(WorkerLocalError::Malformed);
}

struct WorkerLocalEvent
{
	WorkerLocalCommand Command;
	u64 RegistryWatermark;
	std::vector<u8> SpawnPacket;
};

// The native caller serializes access. Birth stamps fence a queued batch from
// entity IDs that are allocated or reused after that batch's events were sent.
class WorkerLocalEvents
{
public:
	explicit WorkerLocalEvents(std::size_t MaxEvents = 256, std::size_t MaxSpawnBytes = 512 * 1024)
		: MaxEvents(MaxEvents), MaxSpawnBytes(MaxSpawnBytes) {}

	void Register(u16 Id)
	{
		if (Births.try_emplace(Id, LastBirth + 1).second)
		{
			++LastBirth;
		}
	}

	void Retire(u16 Id) { Births.erase(Id); }

	bool IsCurrent(u16 Id, u64 Watermark) const
	{
		const auto It = Births.find(Id);
		return It != Births.end() && It->second <= Watermark;
	}

	std::expected<void, WorkerLocalError> Push(xr_span<const u8> Packet)
	{
		if (Closed || Overflowed)
		{
			return std::unexpected(Closed ? WorkerLocalError::Closed : WorkerLocalError::Overflow);
		}
		auto Command = DecodeWorkerLocalEvent(Packet);
		if (!Command)
		{
			return std::unexpected(Command.error());
		}

		const auto SpawnBytes = Command->Action == WorkerLocalAction::Spawn ? Packet.size() : 0;
		if (Pending.size() == MaxEvents || SpawnBytes > MaxSpawnBytes - PendingSpawnBytes)
		{
			Overflowed = true;
			return std::unexpected(WorkerLocalError::Overflow);
		}

		WorkerLocalEvent Event{*Command, LastBirth, {}};
		if (SpawnBytes)
		{
			Event.SpawnPacket.assign(Packet.begin(), Packet.end());
		}
		Pending.push_back(std::move(Event));
		PendingSpawnBytes += SpawnBytes;
		return {};
	}

	std::expected<std::vector<WorkerLocalEvent>, WorkerLocalError> TakeBatch()
	{
		if (Closed || Overflowed)
		{
			return std::unexpected(Closed ? WorkerLocalError::Closed : WorkerLocalError::Overflow);
		}
		PendingSpawnBytes = 0;
		return std::exchange(Pending, {});
	}

	void Close()
	{
		Closed = true;
		Pending.clear();
		PendingSpawnBytes = 0;
		Births.clear();
	}

private:
	std::unordered_map<u16, u64> Births;
	std::vector<WorkerLocalEvent> Pending;
	u64 LastBirth = 0;
	std::size_t PendingSpawnBytes = 0;
	std::size_t MaxEvents;
	std::size_t MaxSpawnBytes;
	bool Overflowed = false;
	bool Closed = false;
};
}
