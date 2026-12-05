#include "ActionResult.h"
#include "WirePayload.h"

namespace Multiplayer::Wire
{
namespace
{
constexpr u8 ShotPresent = 1;

bool IsValid(const Coop::FixedTickActionResult& Result) noexcept
{
	if (!Result.Tick)
	{
		return false;
	}
	switch (Result.Outcome)
	{
	case Coop::ActionOutcome::Accepted:
		return true;
	case Coop::ActionOutcome::Rejected:
	case Coop::ActionOutcome::Expired:
		return !Result.ShotId;
	}
	return false;
}
}

std::optional<xr_array<u8, Detail::ActionOutcomeSize>> Detail::EncodeActionOutcome(const Coop::FixedTickActionResult& Result) noexcept
{
	xr_array<u8, ActionOutcomeSize> Bytes;
	PayloadWriter Writer(Bytes);
	if (!IsValid(Result) || !Writer.WriteInteger(Result.Id) || !Writer.WriteInteger(Result.Tick) ||
		!Writer.WriteInteger(static_cast<u8>(Result.Outcome)) || !Writer.WriteInteger(Result.Reason) ||
		!Writer.WriteInteger(static_cast<u8>(Result.ShotId ? ShotPresent : 0)) || !Writer.WriteInteger(Result.ShotId.value_or(0)))
	{
		return {};
	}
	return Bytes;
}

std::optional<Coop::FixedTickActionResult> Detail::DecodeActionOutcome(xr_span<const u8, ActionOutcomeSize> Bytes) noexcept
{
	PayloadReader Reader(Bytes);
	Coop::FixedTickActionResult Result{*Reader.ReadInteger<u32>(), *Reader.ReadInteger<u64>(),
		static_cast<Coop::ActionOutcome>(*Reader.ReadInteger<u8>()), *Reader.ReadInteger<u16>()};
	const u8 Flags = *Reader.ReadInteger<u8>();
	const u64 Shot = *Reader.ReadInteger<u64>();
	if (Flags == ShotPresent)
	{
		Result.ShotId = Shot;
	}
	else if (Flags || Shot)
	{
		return {};
	}
	return IsValid(Result) ? std::optional(Result) : std::nullopt;
}

std::expected<std::size_t, BoundMessageError> EncodeActionResult(const PlayerActionResult& Message, xr_span<u8> Output) noexcept
{
	const auto Result = Detail::EncodeActionOutcome(Message.Result);
	xr_array<u8, ActionResultPayloadSize> Payload;
	PayloadWriter Writer(Payload);
	if (!Message.Body.IsAssigned() || !Result || !Writer.WriteInteger(Message.Body.ObjectId) ||
		!Writer.WriteInteger(Message.Body.Generation) || !Writer.WriteInteger(Message.Body.LifeId) || !Writer.WriteBytes(*Result))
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
	const EntityRef Body{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()};
	const auto Result = Detail::DecodeActionOutcome(Frame->Payload.last<Detail::ActionOutcomeSize>());
	if (!Body.IsAssigned() || !Result)
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return PlayerActionResult{Frame->Identity, Frame->MessageSequence, Body, *Result};
}
}

