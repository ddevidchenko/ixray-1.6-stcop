#pragma once

#include "AuthoritativeMap.h"
#include "../../xrNetServer/Multiplayer/CoopWorkerInputState.h"
#include "../../xrNetServer/Multiplayer/CoopWorkerMapGameplay.h"

namespace Multiplayer::Coop
{
struct FixedTickCommand
{
	u64 Tick;
	Ipc::MapGameplayInput Input;

	bool operator==(const FixedTickCommand&) const = default;
};

// One lane per live worker binding. The worker validates the world and worker
// incarnation before staging. The map owner serializes staging and execution.
class FixedTickPlayerInput
{
public:
	FixedTickPlayerInput(const AuthoritativeMap& Authority, Ipc::MapActor Actor, u32 ConnectionEpoch) noexcept
		: Authority(Authority), Actor(Actor), ConnectionEpoch(ConnectionEpoch) {}

	[[nodiscard]] u32 Epoch() const noexcept { return ConnectionEpoch; }

	[[nodiscard]] bool Stage(const Ipc::MapGameplayInput& Input) noexcept
	{
		if (!Authority.IsFixedStepReady() || !Actor.Profile || !Actor.LeaseGeneration || !Actor.Body.IsAssigned() ||
			!ConnectionEpoch || Input.Actor != Actor || Input.ConnectionEpoch != ConnectionEpoch || !Held.Stage(Input.Command))
		{
			return false;
		}
		StagedAt = Authority.CompletedFixedTick();
		return true;
	}

	// Select once during the phased tick. A due tick without fresh input uses neutral controls.
	[[nodiscard]] std::optional<FixedTickCommand> Select() noexcept
	{
		const auto Tick = Authority.ActivePhasedTick();
		if (!Tick || *Tick == SelectedAt)
		{
			return {};
		}
		Applied = LastApplied();
		SelectedAt = *Tick;
		Selection.reset();
		Executed = false;
		if (*Tick - StagedAt > HoldTicks)
		{
			Held.Expire();
		}
		if (const auto& Current = Held.Current())
		{
			Selection = FixedTickCommand{*Tick, {Actor, ConnectionEpoch, *Current}};
		}
		return Selection;
	}

	// The simulation owner confirms the exact selection after applying it.
	[[nodiscard]] bool RecordExecution(const FixedTickCommand& Command) noexcept
	{
		if (Executed || Authority.ActivePhasedTick() != Command.Tick || Selection != Command)
		{
			return false;
		}
		Executed = true;
		return true;
	}

	// The clock's completion makes the recorded execution visible to publication.
	[[nodiscard]] std::optional<u32> LastApplied() const noexcept
	{
		if (Executed && Selection && Selection->Tick <= Authority.CompletedFixedTick())
		{
			return Selection->Input.Command.Sequence;
		}
		return Applied;
	}

	// Prepare a body once per tick, including neutral controls when the hold expires.
	template <class Apply>
	void PrepareMovement(Apply ApplySelected) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Prepare || Phase->Tick == SelectedAt)
		{
			return;
		}
		const auto Command = Select();
		const bool AppliedToBody = ApplySelected(Command ? std::optional{Command->Input.Command} : std::nullopt);
		if (Command && AppliedToBody)
		{
			(void)RecordExecution(*Command);
		}
	}

	// Other phases may use the controls applied this tick before the acknowledgement is public.
	[[nodiscard]] std::optional<UserCommand> AppliedThisTick() const noexcept
	{
		if (Executed && Selection && Authority.ActivePhasedTick() == Selection->Tick)
		{
			return Selection->Input.Command;
		}
		return {};
	}

private:
	static constexpr u64 HoldTicks = std::chrono::milliseconds{Ipc::WorkerInputState::HoldMs} / FixedStepClock::Period;

	const AuthoritativeMap& Authority;
	Ipc::MapActor Actor;
	u32 ConnectionEpoch;
	Ipc::HeldWorkerCommand Held;
	u64 StagedAt = 0;
	u64 SelectedAt = 0;
	std::optional<FixedTickCommand> Selection;
	std::optional<u32> Applied;
	bool Executed = false;
};
}

