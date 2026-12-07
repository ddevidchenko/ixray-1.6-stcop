#include "CoopEquipmentMessage.h"
#include "WireEndian.h"
#include "WirePayload.h"

namespace Multiplayer::Coop::Detail
{
SurvivorEquipmentPayload EncodeSurvivorEquipment(const SurvivorEquipment& State) noexcept
{
	SurvivorEquipmentPayload Bytes{};
	auto Fields = xr_span(Bytes);
	Fields[0] = State.ActiveSlot;
	if (const auto& Weapon = State.Firearm)
	{
		Fields[1] = 1;
		Wire::Detail::WriteLittleEndian(Fields.subspan<2, 2>(), Weapon->ObjectId);
		Wire::Detail::WriteLittleEndian(Fields.subspan<4, 8>(), Weapon->Birth);
		Wire::Detail::WriteLittleEndian(Fields.subspan<12, 2>(), Weapon->Magazine);
		Wire::Detail::WriteLittleEndian(Fields.subspan<14, 2>(), Weapon->Chamber);
		Wire::Detail::WriteLittleEndian(Fields.subspan<16, 4>(), Weapon->ReserveRounds);
		std::ranges::copy(Weapon->Section.View(), Fields.subspan<20>().begin());
	}
	return Bytes;
}

std::optional<SurvivorEquipment> DecodeSurvivorEquipment(xr_span<const u8, SurvivorEquipmentBytes> Bytes) noexcept
{
	SurvivorEquipment State{Bytes[0]};
	switch (Bytes[1])
	{
	case 0:
		if (!std::ranges::all_of(Bytes.subspan<2>(), [](u8 Byte) { return Byte == 0; }))
		{
			return {};
		}
		break;
	case 1:
	{
		const auto Section = EquipmentSection::ParsePadded(Bytes.subspan<20>());
		if (!Section)
		{
			return {};
		}
		State.Firearm = EquippedFirearmState{Wire::Detail::ReadLittleEndian<u16>(Bytes.subspan<2, 2>()),
			Wire::Detail::ReadLittleEndian<u64>(Bytes.subspan<4, 8>()), *Section,
			Wire::Detail::ReadLittleEndian<u16>(Bytes.subspan<12, 2>()),
			Wire::Detail::ReadLittleEndian<u16>(Bytes.subspan<14, 2>()),
			Wire::Detail::ReadLittleEndian<u32>(Bytes.subspan<16, 4>())};
		break;
	}
	default:
		return {};
	}
	return State.IsValid() ? std::optional(State) : std::nullopt;
}
}

namespace Multiplayer::Wire
{

std::expected<std::size_t, BoundMessageError> EncodeCoopPlayerEquipment(const CoopPlayerEquipment& Sample, xr_span<u8> Output) noexcept
{
	xr_array<u8, CoopPlayerEquipmentPayloadSize> Payload;
	PayloadWriter Writer(Payload);
	if (!Sample.Value.IsValidFor(Sample.Body) ||
		!Writer.WriteInteger(Sample.Body.ObjectId) || !Writer.WriteInteger(Sample.Body.Generation) ||
		!Writer.WriteInteger(Sample.Body.LifeId) || !Writer.WriteInteger(Sample.Tick) ||
		!Writer.WriteBytes(Coop::Detail::EncodeSurvivorEquipment(Sample.Value)))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Detail::EncodeBoundMessage(MessageType::CoopPlayerEquipment, Sample.Identity, Sample.MessageSequence, Writer.Written(), Output);
}

std::expected<CoopPlayerEquipment, BoundMessageError> DecodeCoopPlayerEquipment(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Detail::DecodeBoundMessage(Bytes, MessageType::CoopPlayerEquipment,
		CoopPlayerEquipmentPayloadSize, CoopPlayerEquipmentPayloadSize);
	if (!Frame)
	{
		return std::unexpected(Frame.error());
	}
	PayloadReader Reader(Frame->Payload);
	const EntityRef Body{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()};
	const auto Tick = *Reader.ReadInteger<u32>();
	const auto Value = Coop::Detail::DecodeSurvivorEquipment(Frame->Payload.last<Coop::Detail::SurvivorEquipmentBytes>());
	if (!Value || !Value->IsValidFor(Body))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return CoopPlayerEquipment{Frame->Identity, Frame->MessageSequence, Body, Tick, *Value};
}
}
