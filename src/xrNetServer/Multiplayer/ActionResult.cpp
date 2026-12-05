#include "ActionResult.h"
#include "WirePayload.h"

namespace Multiplayer::Wire
{
namespace
{
constexpr u8 ShotPresent = 1;

bool IsValid(const PlayerActionResult& Message) noexcept
{
	if (!Message.Body.IsAssigned() || !Message.Result.Tick)
	{
		return false;
	}
	switch (Message.Result.Outcome)
	{
	case Coop::ActionOutcome::Accepted:
		return true;
	case Coop::ActionOutcome::Rejected:
	case Coop::ActionOutcome::Expired:
		return !Message.Result.ShotId;
	}
	return false;
}
}

std::expected<std::size_t, BoundMessageError> EncodeActionResult(const PlayerActionResult& Message, xr_span<u8> Output) noexcept
{
	if (!IsValid(Message))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	const auto& Result = Message.Result;
	xr_array<u8, ActionResultPayloadSize> Payload;
	PayloadWriter Writer(Payload);
	if (!Writer.WriteInteger(Message.Body.ObjectId) || !Writer.WriteInteger(Message.Body.Generation) ||
		!Writer.WriteInteger(Message.Body.LifeId) || !Writer.WriteInteger(Result.Id) || !Writer.WriteInteger(Result.Tick) ||
		!Writer.WriteInteger(static_cast<u8>(Result.Outcome)) || !Writer.WriteInteger(Result.Reason) ||
		!Writer.WriteInteger(static_cast<u8>(Result.ShotId ? ShotPresent : 0)) || !Writer.WriteInteger(Result.ShotId.value_or(0)))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Detail::EncodeBoundMessage(MessageType::ActionResult, Message.Identity, Message.MessageSequence, Writer.Written(), Output);
}

std::expected<PlayerActionResult, BoundMessageError> DecodeActionResult(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Detail::DecodeBoundMessage(Bytes, MessageType::ActionResult, ActionResultPayloadSize, ActionResultPayloadSize);
	if (!Frame)
	{
		return std::unexpected(Frame.error());
	}
	PayloadReader Reader(Frame->Payload);
	PlayerActionResult Message{
		Frame->Identity, Frame->MessageSequence,
		{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()},
		{*Reader.ReadInteger<u32>(), *Reader.ReadInteger<u64>(), static_cast<Coop::ActionOutcome>(*Reader.ReadInteger<u8>()),
			*Reader.ReadInteger<u16>(), {}},
	};
	const u8 Flags = *Reader.ReadInteger<u8>();
	const u64 Shot = *Reader.ReadInteger<u64>();
	if (Flags == ShotPresent)
	{
		Message.Result.ShotId = Shot;
	}
	else if (Flags || Shot)
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	if (!IsValid(Message))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Message;
}
}

