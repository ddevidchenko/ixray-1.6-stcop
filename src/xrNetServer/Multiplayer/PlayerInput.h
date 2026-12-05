#pragma once

#include "BoundMessage.h"
#include "CombatantIdentity.h"

#include <algorithm>
#include <cmath>

namespace Multiplayer
{
inline constexpr s8 MaxMoveAxis = 127;
inline constexpr s16 MaxInputPitch = 16384;

inline constexpr std::size_t MaxInputCommands = 4;
inline constexpr std::size_t MaxInputActions = 8;
inline constexpr std::size_t InputSerialWindowSize = 64;

enum class HeldButton : u16
{
	Fire = 0x0001,
	Aim = 0x0002,
	Sprint = 0x0004,
	Crouch = 0x0008,
	Walk = 0x0010,
};

inline constexpr u16 PlayerHeldButtonMask = static_cast<u16>(HeldButton::Fire) | static_cast<u16>(HeldButton::Aim) |
	static_cast<u16>(HeldButton::Sprint) | static_cast<u16>(HeldButton::Crouch) | static_cast<u16>(HeldButton::Walk);

struct MoveInput
{
	f32 Forward;
	f32 Right;
};

struct UserCommand
{
	u32 Sequence;
	u32 ClientTick;
	s8 Forward;
	s8 Right;
	u16 Yaw;
	s16 Pitch;
	u16 HeldButtons;

	[[nodiscard]] MoveInput GetMove() const noexcept
	{
		const auto ForwardAxis = static_cast<f32>(Forward);
		const auto RightAxis = static_cast<f32>(Right);
		const auto Scale = std::max(static_cast<f32>(MaxMoveAxis), std::hypot(ForwardAxis, RightAxis));
		return {ForwardAxis / Scale, RightAxis / Scale};
	}

	[[nodiscard]] bool IsValid() const noexcept
	{
		return Forward >= -MaxMoveAxis && Right >= -MaxMoveAxis &&
			Pitch >= -MaxInputPitch && Pitch <= MaxInputPitch && (HeldButtons & ~PlayerHeldButtonMask) == 0;
	}
	bool operator==(const UserCommand&) const = default;
};

enum class InputActionKind : u8
{
	FirePress = 1,
	Reload = 2,
	Equip = 3,
	Interact = 4,
	Jump = 5,
};

struct InputAction
{
	u32 Id;
	u32 CommandSequence;
	InputActionKind Kind;
	u8 Parameter;

	[[nodiscard]] bool IsValid() const noexcept
	{
		switch (Kind)
		{
			case InputActionKind::FirePress:
			case InputActionKind::Reload:
			case InputActionKind::Interact:
			case InputActionKind::Jump:
				return Parameter == 0;
			case InputActionKind::Equip:
				return Parameter < 32;
		}
		return false;
	}
	bool operator==(const InputAction&) const = default;
};

class CommandReceiveWindow;
namespace Wire
{
class PlayerInput;
}

class InputRecords
{
public:
	[[nodiscard]] xr_span<const UserCommand> GetCommands() const noexcept { return xr_span(Commands).first(CommandCount); }
	[[nodiscard]] xr_span<const InputAction> GetActions() const noexcept { return xr_span(Actions).first(ActionCount); }

private:
	friend class Wire::PlayerInput;
	friend class CommandReceiveWindow;
	xr_array<UserCommand, MaxInputCommands> Commands{};
	xr_array<InputAction, MaxInputActions> Actions{};
	std::size_t CommandCount = 0;
	std::size_t ActionCount = 0;
};

namespace Wire
{
struct PlayerInputHeader
{
	JoinIdentity Identity;
	u32 MessageSequence;
	EntityRef Body;

	bool operator==(const PlayerInputHeader&) const = default;
};

class PlayerInput
{
public:
	[[nodiscard]] static std::expected<PlayerInput, BoundMessageError> Decode(xr_span<const u8> Bytes) noexcept;
	[[nodiscard]] const PlayerInputHeader& GetHeader() const noexcept { return Header; }
	[[nodiscard]] const InputRecords& GetRecords() const noexcept { return Records; }

private:
	explicit PlayerInput(PlayerInputHeader Header) noexcept : Header(Header) {}

	PlayerInputHeader Header;
	InputRecords Records;
};

[[nodiscard]] std::expected<std::size_t, BoundMessageError> EncodePlayerInput(PlayerInputHeader Header, xr_span<const UserCommand> Commands, xr_span<const InputAction> Actions, xr_span<u8> Output) noexcept;
} // namespace Wire
} // namespace Multiplayer

