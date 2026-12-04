#include "PlayerInput.h"
#include "WirePayload.h"

#include <algorithm>
#include <cmath>

namespace Multiplayer
{
constexpr s8 MaxMoveAxis = 127;

MoveInput UserCommand::GetMove() const noexcept
{
	const auto ForwardAxis = static_cast<f32>(Forward);
	const auto RightAxis = static_cast<f32>(Right);
	const auto Scale = std::max(static_cast<f32>(MaxMoveAxis), std::hypot(ForwardAxis, RightAxis));
	return {ForwardAxis / Scale, RightAxis / Scale};
}

namespace Wire
{
constexpr std::size_t InputHeaderSize = sizeof(u16) + 2 * sizeof(u32) + 2 * sizeof(u8);
constexpr std::size_t CommandSize = 2 * sizeof(u32) + 2 * sizeof(s8) + 2 * sizeof(u16) + sizeof(s16);
constexpr std::size_t ActionSize = 2 * sizeof(u32) + 2 * sizeof(u8);
constexpr std::size_t MaxInputPayload = InputHeaderSize + MaxInputCommands * CommandSize + MaxInputActions * ActionSize;
static_assert(MaxInputPayload <= MaxPayloadSize);

static bool HasValidCounts(std::size_t CommandCount, std::size_t ActionCount) noexcept
{
	return CommandCount <= MaxInputCommands && ActionCount <= MaxInputActions && (CommandCount != 0 || ActionCount != 0);
}

static bool IsValidCommand(const UserCommand& Command) noexcept
{
	constexpr s16 MaxPitch = 16384;
	constexpr u16 KnownButtons = static_cast<u16>(HeldButton::Fire) | static_cast<u16>(HeldButton::Aim) |
								 static_cast<u16>(HeldButton::Sprint) | static_cast<u16>(HeldButton::Crouch) | static_cast<u16>(HeldButton::Walk);
	return Command.Forward >= -MaxMoveAxis && Command.Right >= -MaxMoveAxis &&
		   Command.Pitch >= -MaxPitch && Command.Pitch <= MaxPitch && (Command.HeldButtons & ~KnownButtons) == 0;
}

static bool IsValidAction(const InputAction& Action) noexcept
{
	switch (Action.Kind)
	{
		case InputActionKind::FirePress:
		case InputActionKind::Reload:
		case InputActionKind::Interact:
		case InputActionKind::Jump:
			return Action.Parameter == 0;
		case InputActionKind::Equip:
			return Action.Parameter < 32;
	}
	return false;
}

std::expected<PlayerInput, BoundMessageError> PlayerInput::Decode(xr_span<const u8> Bytes) noexcept
{
	using enum BoundMessageError;
	const auto Frame = Detail::DecodeBoundMessage(Bytes, MessageType::PlayerInput, InputHeaderSize, MaxInputPayload);
	if (!Frame)
	{
		return std::unexpected(Frame.error());
	}

	// The bound decoder checked the fixed header. Validate the entire record extent before reading any records.
	PayloadReader Reader(Frame->Payload);
	const EntityRef Body{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()};
	const auto CommandCount = *Reader.ReadInteger<u8>();
	const auto ActionCount = *Reader.ReadInteger<u8>();
	if (!Body.IsAssigned() || !HasValidCounts(CommandCount, ActionCount))
	{
		return std::unexpected(InvalidPayload);
	}
	const auto ExpectedSize = CommandCount * CommandSize + ActionCount * ActionSize;
	if (Reader.RemainingBytes() != ExpectedSize)
	{
		return std::unexpected(Reader.RemainingBytes() < ExpectedSize ? TruncatedPayload : TrailingPayload);
	}

	PlayerInput Packet({Frame->Identity, Frame->MessageSequence, Body});
	for (std::size_t Index = 0; Index < CommandCount; ++Index)
	{
		const UserCommand Command{
			*Reader.ReadInteger<u32>(),
			*Reader.ReadInteger<u32>(),
			*Reader.ReadInteger<s8>(),
			*Reader.ReadInteger<s8>(),
			*Reader.ReadInteger<u16>(),
			*Reader.ReadInteger<s16>(),
			*Reader.ReadInteger<u16>(),
		};
		if (!IsValidCommand(Command))
		{
			return std::unexpected(InvalidPayload);
		}
		Packet.Records.Commands[Index] = Command;
	}
	for (std::size_t Index = 0; Index < ActionCount; ++Index)
	{
		const InputAction Action{*Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>(), static_cast<InputActionKind>(*Reader.ReadInteger<u8>()), *Reader.ReadInteger<u8>()};
		if (!IsValidAction(Action))
		{
			return std::unexpected(InvalidPayload);
		}
		Packet.Records.Actions[Index] = Action;
	}
	Packet.Records.CommandCount = CommandCount;
	Packet.Records.ActionCount = ActionCount;
	return Packet;
}

std::expected<std::size_t, BoundMessageError> EncodePlayerInput(PlayerInputHeader Header, xr_span<const UserCommand> Commands, xr_span<const InputAction> Actions, xr_span<u8> Output) noexcept
{
	using enum BoundMessageError;
	if (!Header.Body.IsAssigned() || !HasValidCounts(Commands.size(), Actions.size()))
	{
		return std::unexpected(InvalidPayload);
	}
	xr_array<u8, MaxInputPayload> Payload;
	PayloadWriter Writer(Payload);
	if (!Writer.WriteInteger(Header.Body.ObjectId) || !Writer.WriteInteger(Header.Body.Generation) || !Writer.WriteInteger(Header.Body.LifeId) ||
		!Writer.WriteInteger(static_cast<u8>(Commands.size())) || !Writer.WriteInteger(static_cast<u8>(Actions.size())))
	{
		return std::unexpected(InvalidPayload);
	}
	for (const auto& Command : Commands)
	{
		if (!IsValidCommand(Command) || !Writer.WriteInteger(Command.Sequence) || !Writer.WriteInteger(Command.ClientTick) ||
			!Writer.WriteInteger(Command.Forward) || !Writer.WriteInteger(Command.Right) || !Writer.WriteInteger(Command.Yaw) ||
			!Writer.WriteInteger(Command.Pitch) || !Writer.WriteInteger(Command.HeldButtons))
		{
			return std::unexpected(InvalidPayload);
		}
	}
	for (const auto& Action : Actions)
	{
		if (!IsValidAction(Action) || !Writer.WriteInteger(Action.Id) || !Writer.WriteInteger(Action.CommandSequence) ||
			!Writer.WriteInteger(static_cast<u8>(Action.Kind)) || !Writer.WriteInteger(Action.Parameter))
		{
			return std::unexpected(InvalidPayload);
		}
	}
	return Detail::EncodeBoundMessage(MessageType::PlayerInput, Header.Identity, Header.MessageSequence, Writer.Written(), Output);
}
} // namespace Wire
} // namespace Multiplayer

