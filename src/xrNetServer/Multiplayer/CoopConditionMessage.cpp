#include "CoopConditionMessage.h"
#include "WireEndian.h"
#include "WirePayload.h"

#include <bit>

namespace Multiplayer::Coop::Detail
{
SurvivorConditionPayload EncodeSurvivorConditions(const SurvivorConditions& Value) noexcept
{
	SurvivorConditionPayload Bytes;
	const auto Fields = xr_span(Bytes);
	Wire::Detail::WriteLittleEndian(Fields.subspan<0, 4>(), std::bit_cast<u32>(Value.Stamina));
	Wire::Detail::WriteLittleEndian(Fields.subspan<4, 4>(), std::bit_cast<u32>(Value.Radiation));
	Wire::Detail::WriteLittleEndian(Fields.subspan<8, 4>(), std::bit_cast<u32>(Value.Satiety));
	Wire::Detail::WriteLittleEndian(Fields.subspan<12, 4>(), std::bit_cast<u32>(Value.Thirst));
	return Bytes;
}

std::optional<SurvivorConditions> DecodeSurvivorConditions(xr_span<const u8, SurvivorConditionBytes> Bytes) noexcept
{
	const auto Read = [](xr_span<const u8, 4> Field) { return std::bit_cast<f32>(Wire::Detail::ReadLittleEndian<u32>(Field)); };
	const SurvivorConditions Value{Read(Bytes.subspan<0, 4>()), Read(Bytes.subspan<4, 4>()),
		Read(Bytes.subspan<8, 4>()), Read(Bytes.subspan<12, 4>())};
	return Value.IsValid() ? std::optional(Value) : std::nullopt;
}
}

namespace Multiplayer::Wire
{
std::expected<std::size_t, BoundMessageError> EncodeCoopPlayerConditions(const CoopPlayerConditions& Sample, xr_span<u8> Output) noexcept
{
	xr_array<u8, CoopPlayerConditionsPayloadSize> Payload;
	PayloadWriter Writer(Payload);
	if (!Sample.Body.IsAssigned() || !Sample.Value.IsValid() ||
		!Writer.WriteInteger(Sample.Body.ObjectId) || !Writer.WriteInteger(Sample.Body.Generation) ||
		!Writer.WriteInteger(Sample.Body.LifeId) || !Writer.WriteInteger(Sample.Tick) ||
		!Writer.WriteBytes(Coop::Detail::EncodeSurvivorConditions(Sample.Value)))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Detail::EncodeBoundMessage(MessageType::CoopPlayerConditions, Sample.Identity, Sample.MessageSequence, Writer.Written(), Output);
}

std::expected<CoopPlayerConditions, BoundMessageError> DecodeCoopPlayerConditions(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Detail::DecodeBoundMessage(Bytes, MessageType::CoopPlayerConditions,
		CoopPlayerConditionsPayloadSize, CoopPlayerConditionsPayloadSize);
	if (!Frame)
	{
		return std::unexpected(Frame.error());
	}
	PayloadReader Reader(Frame->Payload);
	const EntityRef Body{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()};
	const auto Tick = *Reader.ReadInteger<u32>();
	const auto Value = Coop::Detail::DecodeSurvivorConditions(Frame->Payload.last<Coop::Detail::SurvivorConditionBytes>());
	if (!Body.IsAssigned() || !Value)
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return CoopPlayerConditions{Frame->Identity, Frame->MessageSequence, Body, Tick, *Value};
}
}
