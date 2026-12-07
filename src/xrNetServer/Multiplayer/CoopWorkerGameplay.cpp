#include "CoopWorkerGameplay.h"
#include "CoopHealthMessage.h"
#include "CoopConditionMessage.h"
#include "CoopEquipmentMessage.h"
#include "WireEndian.h"

#include <bit>

namespace Multiplayer::Coop::Ipc
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr xr_array<u8, 4> GameplaySignature{'C', 'M', 'G', 7};
static_assert(MaxOwnerInventoryItems * OwnerInventoryItemBytes <= MaxSnapshotPayload);
constexpr u8 GameplayRequestKind = 1;
constexpr u8 GameplayReplyKind = 2;
constexpr u8 AliveFlag = 1;
constexpr u8 AppliedFlag = 2;
constexpr u8 HealthFlag = 4;
constexpr u8 ConditionsFlag = 8;
constexpr u8 EquipmentFlag = 16;
constexpr u8 ActorSnapshotFlagsMask = AliveFlag | AppliedFlag | HealthFlag | ConditionsFlag | EquipmentFlag;
static_assert(ActorSnapshotSize == 40 + Coop::Detail::SurvivorConditionBytes + Coop::Detail::SurvivorEquipmentBytes + sizeof(u32));

bool ValidAddress(const GameplayAddress& Address) noexcept
{
	if (!Address.Subject.IsBound() || !Address.Lease.Worker.Incarnation || !Address.Lease.Generation ||
		!Address.Body.IsAssigned() || Address.Body.LifeId != Address.Subject.Life || !Address.RequestId)
	{
		return false;
	}
	switch (Address.Operation)
	{
	case GameplayOperation::BindInput:
	case GameplayOperation::SubmitInput:
	case GameplayOperation::ReadInventory: return Address.ConnectionEpoch != 0;
	case GameplayOperation::ReadActor: return Address.ConnectionEpoch == 0;
	}
	return false;
}

Frame EncodeAddress(const GameplayAddress& Address, u8 Kind) noexcept
{
	if (!ValidAddress(Address))
	{
		return {};
	}
	Frame Bytes{GameplaySignature[0], GameplaySignature[1], GameplaySignature[2], GameplaySignature[3], Kind,
		static_cast<u8>(Address.Operation)};
	const auto Fields = xr_span(Bytes);
	WriteLittleEndian(Fields.subspan<8, 8>(), Address.Subject.World.ServerSession);
	WriteLittleEndian(Fields.subspan<16, 4>(), Address.Subject.World.WorldEpoch);
	WriteLittleEndian(Fields.subspan<20, 8>(), Address.Subject.Profile);
	WriteLittleEndian(Fields.subspan<28, 4>(), Address.Subject.Life);
	WriteLittleEndian(Fields.subspan<32, 8>(), Address.Lease.Worker.Incarnation);
	WriteLittleEndian(Fields.subspan<40, 4>(), Address.Lease.Worker.Map);
	WriteLittleEndian(Fields.subspan<44, 8>(), Address.Lease.Generation);
	WriteLittleEndian(Fields.subspan<52, 4>(), Address.ConnectionEpoch);
	WriteLittleEndian(Fields.subspan<56, 2>(), Address.Body.ObjectId);
	WriteLittleEndian(Fields.subspan<58, 4>(), Address.Body.Generation);
	WriteLittleEndian(Fields.subspan<62, 4>(), Address.RequestId);
	return Bytes;
}

std::optional<GameplayAddress> DecodeAddress(xr_span<const u8> Bytes, u8 Kind) noexcept
{
	if (Bytes.size() != FrameSize || !std::ranges::equal(Bytes.first<4>(), GameplaySignature) || Bytes[4] != Kind)
	{
		return {};
	}
	const u32 Life = ReadLittleEndian<u32>(Bytes.subspan<28, 4>());
	const GameplayAddress Address{
		{{ReadLittleEndian<u64>(Bytes.subspan<8, 8>()), ReadLittleEndian<u32>(Bytes.subspan<16, 4>())},
			ReadLittleEndian<u64>(Bytes.subspan<20, 8>()), Life},
		{{ReadLittleEndian<u32>(Bytes.subspan<40, 4>()), ReadLittleEndian<u64>(Bytes.subspan<32, 8>())},
			ReadLittleEndian<u64>(Bytes.subspan<44, 8>())},
		{ReadLittleEndian<u16>(Bytes.subspan<56, 2>()), ReadLittleEndian<u32>(Bytes.subspan<58, 4>()), Life},
		ReadLittleEndian<u32>(Bytes.subspan<52, 4>()), ReadLittleEndian<u32>(Bytes.subspan<62, 4>()),
		static_cast<GameplayOperation>(Bytes[5])
	};
	return ValidAddress(Address) ? std::optional(Address) : std::nullopt;
}

bool Zero(xr_span<const u8> Bytes) noexcept
{
	return std::ranges::all_of(Bytes, [](u8 Byte) { return Byte == 0; });
}
}

Frame EncodeGameplayRequest(const GameplayRequest& Request) noexcept
{
	auto Bytes = EncodeAddress(Request.Address, GameplayRequestKind);
	if (Request.Address.Operation != GameplayOperation::SubmitInput)
	{
		return Request.Input == UserCommand{} ? Bytes : Frame{};
	}
	Detail::WriteGameplayInput(Request.Input, xr_span(Bytes).subspan<66>());
	return Bytes;
}

std::optional<GameplayRequest> DecodeGameplayRequest(xr_span<const u8> Bytes) noexcept
{
	const auto Address = DecodeAddress(Bytes, GameplayRequestKind);
	if (!Address || Bytes[6] || Bytes[7])
	{
		return {};
	}
	if (Address->Operation != GameplayOperation::SubmitInput)
	{
		return Zero(Bytes.subspan<66>()) ? std::optional(GameplayRequest{*Address}) : std::nullopt;
	}
	const auto Input = Detail::ReadGameplayInput(Bytes.subspan<66, Detail::GameplayInputSize>());
	return Input ? std::optional(GameplayRequest{*Address, *Input}) : std::nullopt;
}

Frame EncodeGameplayReply(const GameplayReply& Reply) noexcept
{
	if (Reply.Snapshot.has_value() != (Reply.Accepted && Reply.Address.Operation == GameplayOperation::ReadActor) ||
		Reply.Inventory.has_value() != (Reply.Accepted && Reply.Address.Operation == GameplayOperation::ReadInventory) ||
		(Reply.Inventory && Reply.Inventory->size() > MaxOwnerInventoryItems))
	{
		return {};
	}
	auto Bytes = EncodeAddress(Reply.Address, GameplayReplyKind);
	Bytes[6] = Reply.Accepted;
	if (Reply.Snapshot)
	{
		Bytes[7] = Detail::ActorSnapshotFlags(*Reply.Snapshot);
		WriteLittleEndian(xr_span(Bytes).subspan<66, 4>(), Reply.Snapshot->Tick);
	}
	if (Reply.Inventory)
	{
		WriteLittleEndian(xr_span(Bytes).subspan<66, 2>(), static_cast<u16>(Reply.Inventory->size()));
	}
	return Bytes;
}

ActorSnapshotPayload EncodeActorSnapshot(const ActorSnapshot& State) noexcept
{
	ActorSnapshotPayload Bytes{};
	auto Fields = xr_span<u8>(Bytes);
	const auto WriteFloat = [&](f32 Value) {
		WriteLittleEndian(Fields.first<4>(), std::bit_cast<u32>(Value));
		Fields = Fields.subspan(4);
	};
	for (const f32 Value : State.Position)
	{
		WriteFloat(Value);
	}
	for (const f32 Value : State.Velocity)
	{
		WriteFloat(Value);
	}
	WriteFloat(State.Yaw);
	WriteFloat(State.Pitch);
	WriteLittleEndian(Fields.first<4>(), State.LastAppliedInput.value_or(0));
	Fields = Fields.subspan(4);
	WriteFloat(State.Health.value_or(0.f));
	if (State.Conditions)
	{
		std::ranges::copy(Coop::Detail::EncodeSurvivorConditions(*State.Conditions), Fields.begin());
	}
	if (State.Equipment)
	{
		std::ranges::copy(Coop::Detail::EncodeSurvivorEquipment(*State.Equipment),
			Fields.subspan<Coop::Detail::SurvivorConditionBytes>().begin());
	}
	WriteLittleEndian(Fields.last<sizeof(u32)>(), State.WeaponProfileId);
	return Bytes;
}

std::optional<u16> GameplayReplySize(const Frame& Packet, const GameplayAddress& Address) noexcept
{
	const auto Bytes = xr_span(Packet);
	if (DecodeAddress(Bytes, GameplayReplyKind) != Address || Bytes[6] > 1)
	{
		return {};
	}
	if (Bytes[6] && Address.Operation == GameplayOperation::ReadActor)
	{
		if ((Bytes[7] & ~ActorSnapshotFlagsMask) || !Zero(Bytes.subspan<70>()))
		{
			return {};
		}
		return ActorSnapshotSize;
	}
	if (Bytes[6] && Address.Operation == GameplayOperation::ReadInventory)
	{
		const u16 Count = ReadLittleEndian<u16>(Bytes.subspan<66, 2>());
		return !Bytes[7] && Zero(Bytes.subspan<68>()) && Count <= MaxOwnerInventoryItems
			? std::optional<u16>(static_cast<u16>(Count * OwnerInventoryItemBytes)) : std::nullopt;
	}
	return !Bytes[7] && Zero(Bytes.subspan<66>()) ? std::optional<u16>(0) : std::nullopt;
}

std::optional<GameplayReply> DecodeGameplayReply(const Frame& Packet, const GameplayAddress& Address, xr_span<const u8> Payload) noexcept
{
	const auto Size = GameplayReplySize(Packet, Address);
	if (!Size || Payload.size() != *Size)
	{
		return {};
	}
	GameplayReply Reply{Address, Packet[6] != 0};
	if (Reply.Accepted && Address.Operation == GameplayOperation::ReadInventory)
	{
		try
		{
			Reply.Inventory.emplace(Payload.size() / OwnerInventoryItemBytes);
		}
		catch (...)
		{
			return {};
		}
		if (!DecodeOwnerInventoryItems(Payload, Address.Body, *Reply.Inventory))
		{
			return {};
		}
		return Reply;
	}
	if (!*Size)
	{
		return Reply;
	}
	Reply.Snapshot = Detail::ReadActorSnapshot(ReadLittleEndian<u32>(xr_span(Packet).subspan<66, 4>()), Packet[7], Payload);
	return Reply.Snapshot ? std::optional(Reply) : std::nullopt;
}

namespace Detail
{
void WriteGameplayInput(const UserCommand& Input, xr_span<u8, GameplayInputSize> Fields) noexcept
{
	WriteLittleEndian(Fields.subspan<0, 4>(), Input.Sequence);
	WriteLittleEndian(Fields.subspan<4, 4>(), Input.ClientTick);
	Fields[8] = static_cast<u8>(Input.Forward);
	Fields[9] = static_cast<u8>(Input.Right);
	WriteLittleEndian(Fields.subspan<10, 2>(), Input.Yaw);
	WriteLittleEndian(Fields.subspan<12, 2>(), static_cast<u16>(Input.Pitch));
	WriteLittleEndian(Fields.subspan<14, 2>(), Input.HeldButtons);
}

std::optional<UserCommand> ReadGameplayInput(xr_span<const u8, GameplayInputSize> Bytes) noexcept
{
	const UserCommand Input{
		ReadLittleEndian<u32>(Bytes.subspan<0, 4>()), ReadLittleEndian<u32>(Bytes.subspan<4, 4>()),
		std::bit_cast<s8>(Bytes[8]), std::bit_cast<s8>(Bytes[9]), ReadLittleEndian<u16>(Bytes.subspan<10, 2>()),
		std::bit_cast<s16>(ReadLittleEndian<u16>(Bytes.subspan<12, 2>())), ReadLittleEndian<u16>(Bytes.subspan<14, 2>())
	};
	return Input.IsValid() ? std::optional(Input) : std::nullopt;
}

u8 ActorSnapshotFlags(const ActorSnapshot& State) noexcept
{
	return (State.Alive ? AliveFlag : 0) | (State.LastAppliedInput ? AppliedFlag : 0) |
		(State.Health ? HealthFlag : 0) | (State.Conditions ? ConditionsFlag : 0) | (State.Equipment ? EquipmentFlag : 0);
}

std::optional<ActorSnapshot> ReadActorSnapshot(u32 Tick, u8 Flags, xr_span<const u8> Payload) noexcept
{
	if (Payload.size() != ActorSnapshotSize || (Flags & ~ActorSnapshotFlagsMask))
	{
		return {};
	}
	ActorSnapshot State;
	State.Tick = Tick;
	State.Alive = (Flags & AliveFlag) != 0;
	const auto ReadFloat = [&] {
		const auto Value = std::bit_cast<f32>(ReadLittleEndian<u32>(Payload.first<4>()));
		Payload = Payload.subspan(4);
		return Value;
	};
	for (auto& Value : State.Position)
	{
		Value = ReadFloat();
	}
	for (auto& Value : State.Velocity)
	{
		Value = ReadFloat();
	}
	State.Yaw = ReadFloat();
	State.Pitch = ReadFloat();
	const u32 Sequence = ReadLittleEndian<u32>(Payload.first<4>());
	if (Flags & AppliedFlag)
	{
		State.LastAppliedInput = Sequence;
	}
	Payload = Payload.subspan(4);
	const auto HealthBits = ReadLittleEndian<u32>(Payload.first<4>());
	if (Flags & HealthFlag)
	{
		const auto Health = std::bit_cast<f32>(HealthBits);
		if (!IsValidHealth(Health))
		{
			return {};
		}
		State.Health = Health;
	}
	else if (HealthBits)
	{
		return {};
	}

	const auto ConditionBytes = Payload.subspan<sizeof(u32), Coop::Detail::SurvivorConditionBytes>();
	if (Flags & ConditionsFlag)
	{
		State.Conditions = Coop::Detail::DecodeSurvivorConditions(ConditionBytes);
		if (!State.Conditions)
		{
			return {};
		}
	}
	else if (!Zero(ConditionBytes))
	{
		return {};
	}

	const auto EquipmentBytes = Payload.subspan<sizeof(u32) + Coop::Detail::SurvivorConditionBytes,
		Coop::Detail::SurvivorEquipmentBytes>();
	if (Flags & EquipmentFlag)
	{
		State.Equipment = Coop::Detail::DecodeSurvivorEquipment(EquipmentBytes);
		if (!State.Equipment)
		{
			return {};
		}
	}
	else if (!Zero(EquipmentBytes))
	{
		return {};
	}

	State.WeaponProfileId = ReadLittleEndian<u32>(Payload.last<sizeof(u32)>());
	const auto Finite = [](f32 Value) { return std::isfinite(Value); };
	if (!std::ranges::all_of(State.Position, Finite) || !std::ranges::all_of(State.Velocity, Finite) ||
		!Finite(State.Yaw) || !Finite(State.Pitch) || (Sequence && !State.LastAppliedInput))
	{
		return {};
	}
	return State;
}
}
}
