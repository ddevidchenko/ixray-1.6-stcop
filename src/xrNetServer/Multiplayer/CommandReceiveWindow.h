#pragma once

#include "PlayerInput.h"

#include <bitset>

namespace Multiplayer
{
enum class CommandReceiveError
{
	WrongIdentity,
	WrongBody,
};

class CommandReceiveWindow
{
public:
	// Select the window using the admitted transport connection and create a fresh one for each body life.
	// The simulation owner supplies the expected identity, body, and earliest eligible serials.
	CommandReceiveWindow(JoinIdentity Identity, EntityRef Body, u32 FirstCommand, u32 FirstAction) noexcept;

	// Return new in-range records in wire order. Each serial keeps its first accepted record.
	[[nodiscard]] std::expected<InputRecords, CommandReceiveError> Accept(const Wire::PlayerInput& Packet) noexcept;
	// Advance both floors atomically. Receipt never advances either floor.
	[[nodiscard]] bool Advance(u32 FirstCommand, u32 FirstAction) noexcept;

private:
	struct SequenceWindow
	{
		[[nodiscard]] bool MarkNew(u32 Sequence) noexcept;
		void Advance(u32 NewFirst) noexcept;

		u32 First;
		std::bitset<InputSerialWindowSize> Seen{};
	};

	JoinIdentity Identity;
	EntityRef Body;
	SequenceWindow Commands;
	SequenceWindow Actions;
};
} // namespace Multiplayer

