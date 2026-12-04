#include "CommandReceiveWindow.h"
#include "SerialSequence.h"

namespace Multiplayer
{
CommandReceiveWindow::CommandReceiveWindow(JoinIdentity Identity, EntityRef Body, u32 FirstCommand, u32 FirstAction) noexcept
	: Identity(Identity), Body(Body), Commands{FirstCommand}, Actions{FirstAction}
{
}

bool CommandReceiveWindow::SequenceWindow::MarkNew(u32 Sequence) noexcept
{
	// Unsigned subtraction keeps offsets near the floor valid across counter wrap.
	const u32 Distance = Sequence - First;
	if (Distance >= Seen.size() || Seen[Distance])
	{
		return false;
	}
	Seen[Distance] = true;
	return true;
}

void CommandReceiveWindow::SequenceWindow::Advance(u32 NewFirst) noexcept
{
	Seen >>= NewFirst - First;
	First = NewFirst;
}

std::expected<InputRecords, CommandReceiveError> CommandReceiveWindow::Accept(const Wire::PlayerInput& Packet) noexcept
{
	const auto& Header = Packet.GetHeader();
	if (Header.Identity != Identity)
	{
		return std::unexpected(CommandReceiveError::WrongIdentity);
	}
	if (Header.Body != Body)
	{
		return std::unexpected(CommandReceiveError::WrongBody);
	}

	const auto& Records = Packet.GetRecords();
	InputRecords Accepted;
	for (const auto& Command : Records.GetCommands())
	{
		if (Commands.MarkNew(Command.Sequence))
		{
			Accepted.Commands[Accepted.CommandCount++] = Command;
		}
	}
	for (const auto& Action : Records.GetActions())
	{
		if (Actions.MarkNew(Action.Id))
		{
			Accepted.Actions[Accepted.ActionCount++] = Action;
		}
	}
	return Accepted;
}

bool CommandReceiveWindow::Advance(u32 FirstCommand, u32 FirstAction) noexcept
{
	if (!IsSequenceCurrentOrNewer(FirstCommand, Commands.First) || !IsSequenceCurrentOrNewer(FirstAction, Actions.First))
	{
		return false;
	}
	Commands.Advance(FirstCommand);
	Actions.Advance(FirstAction);
	return true;
}
} // namespace Multiplayer

