#include "CoopMapMessages.h"
#include "JoinBarrierFields.h"
#include "WireEndian.h"

#include <algorithm>

namespace Multiplayer::Coop
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr std::size_t MapNameLimit = 63;
constexpr std::size_t MapVersionLimit = 32;
constexpr std::size_t ObjectOffset = Detail::GrantPayloadSize;
constexpr std::size_t NameLengthOffset = ObjectOffset + sizeof(u16) + sizeof(u32);
constexpr std::size_t AssignmentHeader = NameLengthOffset + 2;
struct CatchUpCombatantTag
{
	u8 Tag;
	Wire::SnapshotRecordKind Kind;
	CatchUpCombatantChange Change;
};

constexpr CatchUpCombatantTag CombatantTags[] = {
	{2, Wire::SnapshotRecordKind::HumanCombatant, CatchUpCombatantChange::Spawn},
	{3, Wire::SnapshotRecordKind::StalkerCombatant, CatchUpCombatantChange::Spawn},
	{4, Wire::SnapshotRecordKind::StalkerCombatant, CatchUpCombatantChange::StalkerDeath},
	{6, Wire::SnapshotRecordKind::MutantCombatant, CatchUpCombatantChange::Spawn},
	{7, Wire::SnapshotRecordKind::MutantCombatant, CatchUpCombatantChange::MutantDeath},
};

bool IsValidChange(const Wire::CombatantSnapshot& Snapshot, CatchUpCombatantChange Change) noexcept
{
	return Change == CatchUpCombatantChange::Spawn || std::visit([](const auto& Value) noexcept
	{
		if constexpr (requires { Value.IsDead(); })
		{
			return Value.IsDead();
		}
		return false;
	}, Snapshot);
}

bool ValidMapName(xr_string_view Name) noexcept
{
	return !Name.empty() && Name.size() <= MapNameLimit &&
		Name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == Name.npos;
}

bool ValidAssignment(const LanMapAssignment& Assignment) noexcept
{
	return Detail::ValidGrant(Assignment.Grant) && Assignment.Body.IsAssigned() &&
		Assignment.Body.LifeId == Assignment.Grant.Survivor.Life &&
		ValidMapName(Assignment.MapName) && IsPlayableMapVersion(Assignment.MapVersion);
}
}

bool IsPlayableMapVersion(xr_string_view Version) noexcept
{
	return !Version.empty() && Version.size() <= MapVersionLimit &&
		Version.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-") == Version.npos;
}

std::optional<std::size_t> EncodeLanMapAssignment(const LanMapAssignment& Assignment, xr_span<u8> Output) noexcept
{
	if (!ValidAssignment(Assignment))
	{
		return {};
	}
	xr_array<u8, AssignmentHeader + MapNameLimit + MapVersionLimit> Buffer;
	auto Bytes = xr_span(Buffer);
	Detail::WriteGrant(Assignment.Grant, Bytes.first<Detail::GrantPayloadSize>());
	WriteLittleEndian(Bytes.subspan<ObjectOffset, 2>(), Assignment.Body.ObjectId);
	WriteLittleEndian(Bytes.subspan<ObjectOffset + 2, 4>(), Assignment.Body.Generation);
	Bytes[NameLengthOffset] = static_cast<u8>(Assignment.MapName.size());
	Bytes[NameLengthOffset + 1] = static_cast<u8>(Assignment.MapVersion.size());
	const auto NameEnd = std::ranges::copy(Assignment.MapName, Bytes.begin() + AssignmentHeader).out;
	std::ranges::copy(Assignment.MapVersion, NameEnd);
	const auto Size = Wire::Detail::EncodeBoundMessage(Wire::MessageType::CoopMapAssignment, Assignment.Peer(),
		Assignment.Grant.MessageSequence, Bytes.first(AssignmentHeader + Assignment.MapName.size() + Assignment.MapVersion.size()), Output);
	return Size ? std::optional(*Size) : std::nullopt;
}

std::optional<LanMapAssignment> DecodeLanMapAssignment(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Wire::Detail::DecodeBoundMessage(Bytes, Wire::MessageType::CoopMapAssignment,
		AssignmentHeader, AssignmentHeader + MapNameLimit + MapVersionLimit);
	if (!Frame)
	{
		return {};
	}
	const auto Fields = Frame->Payload;
	const u8 NameSize = Fields[NameLengthOffset];
	const u8 VersionSize = Fields[NameLengthOffset + 1];
	if (Fields.size() != AssignmentHeader + NameSize + VersionSize)
	{
		return {};
	}
	const auto Grant = Detail::ReadGrant(Frame->Identity, Frame->MessageSequence, Fields.first<Detail::GrantPayloadSize>());
	const auto* Name = reinterpret_cast<const char*>(Fields.data() + AssignmentHeader);
	const LanMapAssignment Assignment{Grant,
		{ReadLittleEndian<u16>(Fields.subspan<ObjectOffset, 2>()),
			ReadLittleEndian<u32>(Fields.subspan<ObjectOffset + 2, 4>()), Grant.Survivor.Life},
		{Name, NameSize}, {Name + NameSize, VersionSize}};
	return ValidAssignment(Assignment) ? std::optional(Assignment) : std::nullopt;
}

std::optional<std::size_t> EncodeCoopControlReady(Wire::ServerJoinBarrier Ready, xr_span<u8> Output) noexcept
{
	if (!Ready.Barrier.BaselineId || !Ready.Barrier.BarrierId)
	{
		return {};
	}
	xr_array<u8, Wire::Detail::BarrierPayloadSize> Bytes;
	Wire::Detail::WriteJoinBarrier(Bytes, Ready.Barrier);
	const auto Size = Wire::Detail::EncodeBoundMessage(Wire::MessageType::CoopControlReady, Ready.Identity, Ready.MessageSequence, Bytes, Output);
	return Size ? std::optional(*Size) : std::nullopt;
}

std::optional<Wire::ServerJoinBarrier> DecodeCoopControlReady(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Wire::Detail::DecodeBoundMessage(Bytes, Wire::MessageType::CoopControlReady,
		Wire::Detail::BarrierPayloadSize, Wire::Detail::BarrierPayloadSize);
	if (!Frame)
	{
		return {};
	}
	const auto Barrier = Wire::Detail::ReadJoinBarrier(Frame->Payload.first<Wire::Detail::BarrierPayloadSize>());
	return Barrier.BaselineId && Barrier.BarrierId ?
		std::optional(Wire::ServerJoinBarrier{Frame->Identity, Frame->MessageSequence, Barrier}) : std::nullopt;
}

std::optional<std::size_t> EncodeCatchUpCombatant(const CatchUpCombatantEvent& Event, xr_span<u8> Output) noexcept
{
	if (!Event.BaselineId || !Event.EventId)
	{
		return {};
	}
	xr_array<u8, CatchUpSpawnHeaderSize + Wire::MaxCombatantRecordSize> Buffer;
	auto Bytes = xr_span(Buffer);
	WriteLittleEndian(Bytes.subspan<0, 4>(), Event.BaselineId);
	WriteLittleEndian(Bytes.subspan<4, 4>(), Event.StateEventSequence);
	WriteLittleEndian(Bytes.subspan<8, 8>(), Event.EventId);
	WriteLittleEndian(Bytes.subspan<16, 4>(), Event.ServerTick);
	const auto Record = std::visit([&](const auto& Snapshot) {
		return Wire::EncodeCombatantSnapshot(Snapshot, Bytes.subspan<CatchUpSpawnHeaderSize>());
	}, Event.Snapshot);
	if (!Record)
	{
		return {};
	}
	const auto Tag = std::ranges::find_if(CombatantTags, [&](const auto& Entry)
	{
		return Entry.Kind == Record->Kind && Entry.Change == Event.Change;
	});
	if (Tag == std::end(CombatantTags) || !IsValidChange(Event.Snapshot, Event.Change))
	{
		return {};
	}
	Bytes[20] = Tag->Tag;
	const auto Size = Wire::Detail::EncodeBoundMessage(Wire::MessageType::CatchUpStateEvent,
		Event.Identity, Event.MessageSequence, Bytes.first(CatchUpSpawnHeaderSize + Record->Payload.size()), Output);
	return Size ? std::optional(*Size) : std::nullopt;
}

std::optional<CatchUpCombatantEvent> DecodeCatchUpCombatant(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Wire::Detail::DecodeBoundMessage(Bytes, Wire::MessageType::CatchUpStateEvent,
		CatchUpSpawnHeaderSize + Wire::HumanCombatantRecordSize, CatchUpSpawnHeaderSize + Wire::MaxCombatantRecordSize);
	if (!Frame)
	{
		return {};
	}
	const auto Fields = Frame->Payload;
	const auto Tag = std::ranges::find(CombatantTags, Fields[20], &CatchUpCombatantTag::Tag);
	if (Tag == std::end(CombatantTags))
	{
		return {};
	}
	const auto Snapshot = Wire::DecodeCombatantSnapshot({Tag->Kind, Fields.subspan<CatchUpSpawnHeaderSize>()});
	const u32 BaselineId = ReadLittleEndian<u32>(Fields.subspan<0, 4>());
	const u64 EventId = ReadLittleEndian<u64>(Fields.subspan<8, 8>());
	if (!Snapshot || !BaselineId || !EventId || !IsValidChange(*Snapshot, Tag->Change))
	{
		return {};
	}
	return CatchUpCombatantEvent{Frame->Identity, Frame->MessageSequence, BaselineId, ReadLittleEndian<u32>(Fields.subspan<4, 4>()),
		EventId, ReadLittleEndian<u32>(Fields.subspan<16, 4>()), *Snapshot, Tag->Change};
}

std::optional<std::size_t> EncodeCatchUpSpawn(const CatchUpSpawn& Event, xr_span<u8> Output) noexcept
{
	return Event.Change == CatchUpCombatantChange::Spawn ? EncodeCatchUpCombatant(Event, Output) : std::nullopt;
}

std::optional<CatchUpSpawn> DecodeCatchUpSpawn(xr_span<const u8> Bytes) noexcept
{
	const auto Event = DecodeCatchUpCombatant(Bytes);
	return Event && Event->Change == CatchUpCombatantChange::Spawn ? Event : std::nullopt;
}
}
