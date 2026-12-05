#pragma once

#include "PlayerInput.h"
#include "SerialSequence.h"

namespace Multiplayer::Coop::Ipc
{
// A bounded mailbox for the latest held input. Expiry preserves the serial floor.
class HeldWorkerCommand
{
public:
	[[nodiscard]] bool Stage(const UserCommand& Input) noexcept
	{
		if (!Input.IsValid() || (Newest && !IsSequenceNewer(Input.Sequence, *Newest)))
		{
			return false;
		}
		Held = Input;
		Newest = Input.Sequence;
		return true;
	}

	[[nodiscard]] const std::optional<UserCommand>& Current() const noexcept { return Held; }
	void Expire() noexcept { Held.reset(); }

private:
	std::optional<UserCommand> Held;
	std::optional<u32> Newest;
};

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
			Held = {};
			Applied.reset();
		}
		return true;
	}
	bool Stage(u32 Epoch, const UserCommand& Input, u32 Now) noexcept
	{
		if (!ConnectionEpoch || Epoch != ConnectionEpoch || !Held.Stage(Input))
		{
			return false;
		}
		StagedAt = Now;
		return true;
	}
	[[nodiscard]] std::optional<UserCommand> Consume(u32 Now) noexcept
	{
		if (Now - StagedAt > HoldMs)
		{
			Held.Expire();
		}
		const auto& Current = Held.Current();
		if (Current)
		{
			Applied = Current->Sequence;
		}
		return Current;
	}
	[[nodiscard]] std::optional<u32> LastApplied() const noexcept { return Applied; }

private:
	u32 ConnectionEpoch = 0;
	u32 StagedAt = 0;
	HeldWorkerCommand Held;
	std::optional<u32> Applied;
};
}
