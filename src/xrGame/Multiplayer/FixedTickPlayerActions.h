#pragma once

#include "AuthoritativeMap.h"
#include "../../xrNetServer/Multiplayer/ActionResult.h"
#include "../../xrNetServer/Multiplayer/CoopWorkerMapGameplay.h"

namespace Multiplayer::Coop
{
using PlayerActionInput = Ipc::MapActionInput;

struct ActionDecision
{
	bool Accepted;
	u16 Reason = 0;
	std::optional<u64> ShotId;
};

enum class ActionReceiptStatus { Queued, Retry, OutsideWindow, Invalid };

struct ActionReceipt
{
	ActionReceiptStatus Status;
	std::optional<FixedTickActionResult> Result;

	bool operator==(const ActionReceipt&) const = default;
};

// One window per live worker binding, on the serialized map owner.
class FixedTickPlayerActions
{
public:
	FixedTickPlayerActions(const AuthoritativeMap& Authority, Ipc::MapActor Actor, u32 ConnectionEpoch,
		u32 LifetimeTicks, u32 FirstAction = 0) noexcept
		: Authority(Authority), Actor(Actor), ConnectionEpoch(ConnectionEpoch), LifetimeTicks(LifetimeTicks), FirstAction(FirstAction) {}

	[[nodiscard]] ActionReceipt Stage(const PlayerActionInput& Input) noexcept
	{
		if (!Authority.IsFixedStepReady() || !Actor.Profile || !Actor.LeaseGeneration || !Actor.Body.IsAssigned() ||
			!ConnectionEpoch || Input.Actor != Actor || Input.ConnectionEpoch != ConnectionEpoch || !Input.Action.IsValid())
		{
			return {ActionReceiptStatus::Invalid, {}};
		}
		const u32 Id = Input.Action.Id;
		if (!InWindow(Id))
		{
			return {ActionReceiptStatus::OutsideWindow, {}};
		}
		const u64 Completed = Authority.CompletedFixedTick();
		auto& Slot = Slots[Index(Id)];
		if (Slot)
		{
			const auto Result = CommittedResult(*Slot);
			if (Result && !Slot->SubmissionOrder && !RetryGraceElapsed(*Slot, Completed))
			{
				Slot->SubmissionOrder = NextSubmissionOrder++;
			}
			return {ActionReceiptStatus::Retry, Result};
		}
		Slot.emplace(Entry{Input.Action, Completed, {}, {}, {}});
		return {ActionReceiptStatus::Queued, {}};
	}

	[[nodiscard]] std::optional<FixedTickActionResult> Result(u32 Id) const noexcept
	{
		if (InWindow(Id))
		{
			const auto& Slot = Slots[Index(Id)];
			if (Slot)
			{
				return CommittedResult(*Slot);
			}
		}
		return {};
	}

	// A refused submission leaves the oldest demand at the head. A retry of an
	// confirmed result during the retry grace waits behind other queued results.
	[[nodiscard]] std::optional<ActionResultSubmission> PeekSubmission() const noexcept
	{
		const Entry* Next = nullptr;
		for (const auto& Slot : Slots)
		{
			if (Slot && Slot->SubmissionOrder && (!Next || *Slot->SubmissionOrder < *Next->SubmissionOrder) &&
				CommittedResult(*Slot))
			{
				Next = &*Slot;
			}
		}
		if (Next)
		{
			return ActionResultSubmission{Actor.Body, ConnectionEpoch, *Next->SubmissionOrder, *Next->Resolution};
		}
		return {};
	}

	// The first exact transport confirmation starts a grace period of LifetimeTicks.
	// Later confirmations clear resend demand and keep the original deadline.
	[[nodiscard]] bool ConfirmSubmission(const ActionResultSubmission& Submitted) noexcept
	{
		if (PeekSubmission() != Submitted)
		{
			return false;
		}
		auto& Slot = *Slots[Index(Submitted.Result.Id)];
		Slot.SubmissionOrder.reset();
		if (!Slot.FirstConfirmedAt)
		{
			Slot.FirstConfirmedAt = Authority.CompletedFixedTick();
		}
		return true;
	}

	// The owner services the lane during a phased tick. ExecuteAction validates
	// and resolves one action synchronously. A true return means it was called.
	template <class Execute>
	[[nodiscard]] bool RunNext(Execute ExecuteAction) noexcept
	{
		const auto Tick = Authority.ActivePhasedTick();
		if (!Tick || *Tick == ServedTick)
		{
			return false;
		}
		ServedTick = *Tick;
		RetireConfirmedPrefix(Authority.CompletedFixedTick());
		Entry* Next = nullptr;
		for (u32 Offset = 0; Offset < InputSerialWindowSize; ++Offset)
		{
			auto& Slot = Slots[Index(FirstAction + Offset)];
			if (!Slot || Slot->Resolution)
			{
				continue;
			}
			if (*Tick - Slot->ReceivedAt > LifetimeTicks)
			{
				Resolve(*Slot, {Slot->Action.Id, *Tick, ActionOutcome::Expired, 0, {}});
			}
			else if (!Next)
			{
				Next = &*Slot;
			}
		}
		if (!Next)
		{
			return false;
		}
		const auto Action = Next->Action;
		const ActionDecision Decision = ExecuteAction(*Tick, Action);
		Resolve(*Next, {Action.Id, *Tick, Decision.Accepted ? ActionOutcome::Accepted : ActionOutcome::Rejected,
			Decision.Reason, Decision.Accepted ? Decision.ShotId : std::nullopt});
		return true;
	}

	template <class Publish>
	void PublishResults(u64 Tick, Publish PublishResult) const noexcept
	{
		if (Tick > Authority.CompletedFixedTick())
		{
			return;
		}
		const u32 First = FirstAction;
		for (u32 Offset = 0; Offset < InputSerialWindowSize; ++Offset)
		{
			if (const auto Action = Result(First + Offset); Action && Action->Tick == Tick)
			{
				PublishResult(*Action);
			}
		}
	}

private:
	// The serial window maps to distinct slots even across counter wrap.
	static_assert((u64{1} << 32) % InputSerialWindowSize == 0);

	struct Entry
	{
		InputAction Action;
		u64 ReceivedAt;
		std::optional<FixedTickActionResult> Resolution;
		std::optional<u64> SubmissionOrder;
		std::optional<u64> FirstConfirmedAt;
	};

	[[nodiscard]] bool RetryGraceElapsed(const Entry& Slot, u64 Completed) const noexcept
	{
		return Slot.FirstConfirmedAt && Completed - *Slot.FirstConfirmedAt > LifetimeTicks;
	}

	void RetireConfirmedPrefix(u64 Completed) noexcept
	{
		u32 First = FirstAction;
		for (u32 Offset = 0; Offset < InputSerialWindowSize; ++Offset)
		{
			const u32 Id = FirstAction + Offset;
			auto& Slot = Slots[Index(Id)];
			if (!Slot)
			{
				continue;
			}
			if (Slot->SubmissionOrder || !RetryGraceElapsed(*Slot, Completed))
			{
				break;
			}
			// A later eligible outcome can close a gap. Empty suffix slots
			// provide no evidence that the sender has used those serials.
			Slot.reset();
			First = Id + 1;
		}
		FirstAction = First;
	}

	void Resolve(Entry& Slot, FixedTickActionResult Result) noexcept
	{
		Slot.Resolution = Result;
		Slot.SubmissionOrder = NextSubmissionOrder++;
	}

	[[nodiscard]] bool InWindow(u32 Id) const noexcept { return Id - FirstAction < InputSerialWindowSize; }
	[[nodiscard]] static std::size_t Index(u32 Id) noexcept { return Id % InputSerialWindowSize; }

	[[nodiscard]] std::optional<FixedTickActionResult> CommittedResult(const Entry& Slot) const noexcept
	{
		if (Slot.Resolution && Slot.Resolution->Tick <= Authority.CompletedFixedTick())
		{
			return Slot.Resolution;
		}
		return {};
	}

	const AuthoritativeMap& Authority;
	Ipc::MapActor Actor;
	u32 ConnectionEpoch;
	u32 LifetimeTicks;
	u32 FirstAction;
	u64 ServedTick = 0;
	u64 NextSubmissionOrder = 0;
	xr_array<std::optional<Entry>, InputSerialWindowSize> Slots;
};
}

