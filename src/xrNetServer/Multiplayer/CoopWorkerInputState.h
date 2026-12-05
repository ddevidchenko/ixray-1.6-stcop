#pragma once

#include "PlayerInput.h"
#include "SerialSequence.h"

namespace Multiplayer::Coop::Ipc
{
// One held command per body. The command expires in simulation time and is
// replaced only by a newer serial from the currently bound connection.
class WorkerInputState
{
public:
	static constexpr u32 HoldMs = 250;
	bool Bind(u32 Epoch) noexcept
	{
		if (!Epoch || Epoch < ConnectionEpoch)
		{
			return false;
		}
		if (Epoch != ConnectionEpoch)
		{
			ConnectionEpoch = Epoch;
			Held.reset();
			Newest.reset();
			Applied.reset();
		}
		return true;
	}
	bool Stage(u32 Epoch, const UserCommand& Input, u32 Now) noexcept
	{
		if (!ConnectionEpoch || Epoch != ConnectionEpoch || !Input.IsValid() ||
			(Newest && !IsSequenceNewer(Input.Sequence, *Newest)))
		{
			return false;
		}
		Held = Input;
		Newest = Input.Sequence;
		StagedAt = Now;
		return true;
	}
	[[nodiscard]] std::optional<UserCommand> Consume(u32 Now) noexcept
	{
		if (Held && Now - StagedAt > HoldMs)
		{
			Held.reset();
		}
		if (Held)
		{
			Applied = Held->Sequence;
		}
		return Held;
	}
	[[nodiscard]] std::optional<u32> LastApplied() const noexcept { return Applied; }

private:
	u32 ConnectionEpoch = 0;
	u32 StagedAt = 0;
	std::optional<UserCommand> Held;
	std::optional<u32> Newest;
	std::optional<u32> Applied;
};
}
