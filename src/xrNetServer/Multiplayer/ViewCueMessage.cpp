#include "ViewCueMessage.h"
#include "WirePayload.h"

namespace Multiplayer::Wire
{
namespace
{
constexpr std::size_t MaxSectionBytes = Coop::EffectorSection::Capacity - 1;
}

std::expected<std::size_t, BoundMessageError> EncodeViewCues(const PlayerViewCues& Message, xr_span<u8> Output) noexcept
{
	const auto Cues = Message.Cues.View();
	xr_array<u8, MaxViewCuesPayloadSize> Payload;
	PayloadWriter Writer(Payload);
	bool Written = Message.Body.IsAssigned() && !Cues.empty() && Writer.WriteInteger(Message.Body.ObjectId) &&
		Writer.WriteInteger(Message.Body.Generation) && Writer.WriteInteger(Message.Body.LifeId) &&
		Writer.WriteInteger(static_cast<u8>(Cues.size()));
	for (const auto& Cue : Cues)
	{
		Written = Written && Writer.WriteUtf8(Cue.Effector.View(), MaxSectionBytes) && Writer.WriteFiniteFloat(Cue.Scale);
	}
	if (!Written)
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Detail::EncodeBoundMessage(MessageType::ViewCues, Message.Identity, Message.MessageSequence, Writer.Written(), Output);
}

std::expected<PlayerViewCues, BoundMessageError> DecodeViewCues(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Detail::DecodeBoundMessage(Bytes, MessageType::ViewCues, MinViewCuesPayloadSize, MaxViewCuesPayloadSize);
	if (!Frame)
	{
		return std::unexpected(Frame.error());
	}
	PayloadReader Reader(Frame->Payload);
	PlayerViewCues Message{Frame->Identity, Frame->MessageSequence,
		{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()}};
	const u8 Count = *Reader.ReadInteger<u8>();
	if (!Message.Body.IsAssigned() || !Count || Count > Coop::MaxViewCues)
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	for (u8 Index = 0; Index < Count; ++Index)
	{
		const auto Name = Reader.ReadUtf8(MaxSectionBytes);
		const auto Scale = Name ? Reader.ReadFiniteFloat() : std::unexpected(Name.error());
		const auto Section = Scale ? Coop::EffectorSection::Parse(*Name) : std::nullopt;
		if (!Section || !Message.Cues.Record({*Section, *Scale}))
		{
			return std::unexpected(BoundMessageError::InvalidPayload);
		}
	}
	if (Reader.RemainingBytes())
	{
		return std::unexpected(BoundMessageError::TrailingPayload);
	}
	return Message;
}
}
