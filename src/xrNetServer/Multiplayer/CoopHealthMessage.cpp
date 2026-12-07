#include "CoopHealthMessage.h"
#include "WirePayload.h"

namespace Multiplayer::Wire
{
std::expected<std::size_t, BoundMessageError> EncodeCoopPlayerHealth(const CoopPlayerHealth& Health, xr_span<u8> Output) noexcept
{
	xr_array<u8, CoopPlayerHealthPayloadSize> Payload;
	PayloadWriter Writer(Payload);
	if (!Health.Body.IsAssigned() || !Coop::IsValidHealth(Health.Value) ||
		!Writer.WriteInteger(Health.Body.ObjectId) || !Writer.WriteInteger(Health.Body.Generation) ||
		!Writer.WriteInteger(Health.Body.LifeId) || !Writer.WriteInteger(Health.Tick) || !Writer.WriteFiniteFloat(Health.Value))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Detail::EncodeBoundMessage(MessageType::CoopPlayerHealth, Health.Identity, Health.MessageSequence, Writer.Written(), Output);
}

std::expected<CoopPlayerHealth, BoundMessageError> DecodeCoopPlayerHealth(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Detail::DecodeBoundMessage(Bytes, MessageType::CoopPlayerHealth, CoopPlayerHealthPayloadSize, CoopPlayerHealthPayloadSize);
	if (!Frame)
	{
		return std::unexpected(Frame.error());
	}
	PayloadReader Reader(Frame->Payload);
	const EntityRef Body{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()};
	const auto Tick = *Reader.ReadInteger<u32>();
	const auto Value = Reader.ReadFiniteFloat();
	if (!Body.IsAssigned() || !Value || !Coop::IsValidHealth(*Value))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return CoopPlayerHealth{Frame->Identity, Frame->MessageSequence, Body, Tick, *Value};
}
}
