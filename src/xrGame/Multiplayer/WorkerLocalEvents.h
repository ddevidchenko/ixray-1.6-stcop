#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "../../xrEngine/AI/HitType.h"
#include "../../xrServerEntities/xrMessages.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <expected>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Multiplayer
{
enum class WorkerLocalAction { Spawn, Take, ForcedTake, Drop, Destroy, ZoneState, Hit, Death, WeaponState, EmissionRecovery };
enum class WorkerLocalEventLane { World, Combat };
enum class WorkerLocalError { Unsupported, Malformed, Overflow, Closed };
struct WorkerLocalCommand
{
	WorkerLocalAction Action;
	u16 Target;
	u16 Item = u16(-1);
	u8 Value = 0;
};

inline constexpr std::size_t WorkerLocalEventLimit = 256;
inline constexpr std::size_t WorkerLocalPacketLimit = 16 * 1024;

namespace WorkerLocalEventEncoding
{
inline u16 ReadWord(xr_span<const u8> Bytes, std::size_t Offset)
{
	return u16(u16(Bytes[Offset]) | (u16(Bytes[Offset + 1]) << 8));
}

inline float ReadFloat(xr_span<const u8> Bytes, std::size_t Offset)
{
	return std::bit_cast<float>(u32(ReadWord(Bytes, Offset)) | (u32(ReadWord(Bytes, Offset + sizeof(u16))) << 16));
}

inline bool IsValidDamage(xr_span<const u8> Body, bool HasStatistics)
{
	// SHit::Write_Packet_Cont in multiplayer. Native code decodes the hit
	// after this check so neither a partial record nor statistics drive damage.
	constexpr std::size_t PowerOffset = 3 * sizeof(u16);
	constexpr std::size_t PositionOffset = PowerOffset + sizeof(float) + sizeof(u16);
	constexpr std::size_t ImpulseOffset = PositionOffset + 3 * sizeof(float);
	constexpr std::size_t TypeOffset = ImpulseOffset + sizeof(float);
	constexpr std::size_t BaseSize = TypeOffset + sizeof(u16);
	if (Body.size() < BaseSize)
	{
		return false;
	}
	const u16 Type = ReadWord(Body, TypeOffset);
	const bool FireWound = Type == ALife::eHitTypeFireWound;
	const std::size_t Size = BaseSize + (FireWound ? sizeof(float) : 0) + (HasStatistics ? 2 * sizeof(u32) : 0);
	if (Type >= ALife::eHitTypeMax || Body.size() != Size)
	{
		return false;
	}

	const auto Nonnegative = [&](std::size_t Offset) {
		const float Value = ReadFloat(Body, Offset);
		return std::isfinite(Value) && Value >= 0.f;
	};
	return Nonnegative(PowerOffset) && Nonnegative(ImpulseOffset) &&
		std::isfinite(ReadFloat(Body, PositionOffset)) &&
		std::isfinite(ReadFloat(Body, PositionOffset + sizeof(float))) &&
		std::isfinite(ReadFloat(Body, PositionOffset + 2 * sizeof(float))) &&
		(!FireWound || Nonnegative(BaseSize));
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
	case GE_HIT:
	case GE_HIT_STATISTIC:
		if (IsValidDamage(Body, Type == GE_HIT_STATISTIC))
		{
			return WorkerLocalCommand{Hit, Target, ReadWord(Body, 0)};
		}
		break;
	case GE_DIE:
		if (Body.size() == sizeof(u16) + sizeof(u32))
		{
			return WorkerLocalCommand{Death, Target, ReadWord(Body, 0)};
		}
		break;
	case GE_ZONE_STATE_CHANGE:
	case GE_WPN_STATE_CHANGE:
		if (Body.size() == sizeof(u8))
		{
			const auto Action = Type == GE_WPN_STATE_CHANGE ? WeaponState : ZoneState;
			return WorkerLocalCommand{Action, Target, u16(-1), Body.front()};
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
	std::vector<u8> PacketBytes;
	u64 Emission = 0;
};

// The native caller serializes access. Birth stamps fence a queued batch from
// entity IDs that are allocated or reused after that batch's events were sent.
class WorkerLocalEvents
{
public:
	explicit WorkerLocalEvents(std::size_t MaxEvents = WorkerLocalEventLimit, std::size_t MaxPacketBytes = 512 * 1024)
		: MaxEvents(MaxEvents), MaxPacketBytes(MaxPacketBytes) {}

	u64 Register(u16 Id)
	{
		const auto [Entry, Inserted] = Births.try_emplace(Id, LastBirth + 1);
		if (Inserted)
		{
			++LastBirth;
		}
		return Entry->second;
	}

	void Retire(u16 Id) { Births.erase(Id); }

	u64 Birth(u16 Id, u64 Watermark) const
	{
		const auto It = Births.find(Id);
		return It != Births.end() && It->second <= Watermark ? It->second : 0;
	}

	bool IsCurrent(u16 Id, u64 Watermark) const { return Birth(Id, Watermark) != 0; }

	[[nodiscard]] std::expected<void, WorkerLocalError> Status() const noexcept
	{
		if (Closed || Overflowed)
		{
			return std::unexpected(Closed ? WorkerLocalError::Closed : WorkerLocalError::Overflow);
		}
		return {};
	}

	// Locally sampled commands can require the target's exact birth at admission.
	std::expected<void, WorkerLocalError> Push(xr_span<const u8> Packet, std::optional<u64> TargetBirth = {})
	{
		if (const auto State = Status(); !State)
		{
			return State;
		}
		auto Command = DecodeWorkerLocalEvent(Packet);
		if (!Command)
		{
			return std::unexpected(Command.error());
		}

		if (TargetBirth && (!*TargetBirth || Birth(Command->Target, *TargetBirth) != *TargetBirth))
		{
			return {};
		}

		const bool KeepPacket = Command->Action == WorkerLocalAction::Spawn || Command->Action == WorkerLocalAction::Hit;
		return Append(*Command, KeepPacket ? Packet : xr_span<const u8>{});
	}

	std::expected<void, WorkerLocalError> PushEmissionRecovery(u64 Emission)
	{
		if (const auto State = Status(); !State)
		{
			return State;
		}
		if (!Emission)
		{
			return std::unexpected(WorkerLocalError::Malformed);
		}
		if (Emission <= LastRecovery)
		{
			return {};
		}
		const auto Result = Append({WorkerLocalAction::EmissionRecovery, u16(-1)}, {}, Emission);
		if (Result)
		{
			LastRecovery = Emission;
		}
		return Result;
	}

	[[nodiscard]] std::expected<std::vector<WorkerLocalEvent>, WorkerLocalError> TakeBatch(WorkerLocalEventLane Lane)
	{
		if (const auto State = Status(); !State)
		{
			return std::unexpected(State.error());
		}
		auto& Pending = Lane == WorkerLocalEventLane::Combat ? Combat : World;
		Pending.PacketBytes = 0;
		return std::exchange(Pending.Events, {});
	}

	void Close()
	{
		Closed = true;
		World = {};
		Combat = {};
		Births.clear();
	}

private:
	std::expected<void, WorkerLocalError> Append(WorkerLocalCommand Command, xr_span<const u8> Packet, u64 Emission = 0)
	{
		if (World.Events.size() + Combat.Events.size() == MaxEvents ||
			Packet.size() > MaxPacketBytes - World.PacketBytes - Combat.PacketBytes)
		{
			Overflowed = true;
			return std::unexpected(WorkerLocalError::Overflow);
		}

		WorkerLocalEvent Event{Command, LastBirth, {}, Emission};
		if (!Packet.empty())
		{
			Event.PacketBytes.assign(Packet.begin(), Packet.end());
		}
		auto& Pending = (Command.Action == WorkerLocalAction::Hit || Command.Action == WorkerLocalAction::Death) ? Combat : World;
		Pending.Events.push_back(std::move(Event));
		Pending.PacketBytes += Packet.size();
		return {};
	}

	struct PendingBatch
	{
		std::vector<WorkerLocalEvent> Events;
		std::size_t PacketBytes = 0;
	};
	std::unordered_map<u16, u64> Births;
	PendingBatch World;
	PendingBatch Combat;
	u64 LastBirth = 0;
	u64 LastRecovery = 0;
	std::size_t MaxEvents;
	std::size_t MaxPacketBytes;
	bool Overflowed = false;
	bool Closed = false;
};

// AccessQueue serializes queue access. The batch is applied and reconciled
// outside that access, so callbacks may enqueue work for a later batch.
template <class Access, class Apply>
[[nodiscard]] std::expected<void, WorkerLocalError> DrainWorkerLocalBatch(WorkerLocalEventLane Lane, Access AccessQueue, Apply ApplyBatch)
{
	const auto Batch = AccessQueue([Lane](WorkerLocalEvents& Queue) { return Queue.TakeBatch(Lane); });
	if (!Batch)
	{
		return std::unexpected(Batch.error());
	}
	ApplyBatch(xr_span<const WorkerLocalEvent>(*Batch));
	return AccessQueue([](const WorkerLocalEvents& Queue) { return Queue.Status(); });
}

// The recovery marker was queued in the previous boundary. Finish the ordinary
// events from that tick before sampling occupancy or applying the final field states.
template <class Apply, class Reconcile, class Recover>
[[nodiscard]] bool ApplyWorkerWorldBatch(xr_span<const WorkerLocalEvent> Batch, Apply ApplyEvent, Reconcile ReconcileLive, Recover ApplyRecovery)
{
	bool Changed = false;
	for (const auto& Event : Batch)
	{
		if (Event.Command.Action != WorkerLocalAction::EmissionRecovery)
		{
			ApplyEvent(Event);
			Changed = true;
		}
	}
	if (Changed && !ReconcileLive())
	{
		return false;
	}
	for (const auto& Event : Batch)
	{
		if (Event.Command.Action == WorkerLocalAction::EmissionRecovery && !ApplyRecovery(Event))
		{
			return false;
		}
	}
	return true;
}

template <class World, class Rules, class Reconcile, class Validate>
[[nodiscard]] bool RunWorkerMapBoundary(World ApplyWorldEvents, Rules AdvanceRules, Reconcile ReconcileRules, Validate ValidateQueue)
{
	if (!ApplyWorldEvents())
	{
		return false;
	}
	AdvanceRules();
	return ReconcileRules() && ValidateQueue();
}
}

