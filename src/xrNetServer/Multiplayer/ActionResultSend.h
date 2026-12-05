#pragma once

#include "ActionResult.h"
#include "ReliableSendQueue.h"

namespace Multiplayer::Coop
{
enum class ActionResultSendStatus
{
	Idle,
	Submitted,
	Deferred,
	InvalidSource,
	TimedOut,
	ControlFailed,
	TransportFailed,
};

// The peer owner keeps one sender for the bound body. PeekSubmission supplies
// the exact committed head and ConfirmSubmission consumes its send demand.
class ActionResultSend
{
public:
	ActionResultSend(JoinIdentity Identity, EntityRef Body, u64 MaxWaitMs) noexcept
		: Identity(Identity), Body(Body), MaxWaitMs(MaxWaitMs) {}
	ActionResultSend(const ActionResultSend&) = delete;
	ActionResultSend& operator=(const ActionResultSend&) = delete;

	// The owner supplies the same monotonic clock as Control. Send borrows the
	// frame for one native attempt and leaves the source, queue, sender and
	// shared message sequence to the owner.
	template <class Source, class Sender>
		requires std::is_nothrow_invocable_r_v<ReliableSendAttempt, Sender&, xr_span<const u8>>
	[[nodiscard]] ActionResultSendStatus SubmitNext(Source& Results, const ReliableSendQueue& Control,
		u32& NextMessageSequence, u64 NowMs, Sender&& Send) noexcept
	{
		if (Failure)
		{
			return *Failure;
		}
		const auto Pending = Results.PeekSubmission();
		if (!Pending)
		{
			WaitingSince.reset();
			return ActionResultSendStatus::Idle;
		}
		if (!Identity.IsBound() || Pending->Body != Body || Pending->ConnectionEpoch != Identity.ConnectionEpoch)
		{
			return Stop(ActionResultSendStatus::InvalidSource);
		}
		const auto ControlStatus = Control.Inspect(NowMs);
		if (ControlStatus.Failure != ReliableSendFailure::None)
		{
			return Stop(ActionResultSendStatus::ControlFailed);
		}
		if (!WaitingSince)
		{
			WaitingSince = NowMs;
		}
		if (NowMs - *WaitingSince >= MaxWaitMs)
		{
			return Stop(ActionResultSendStatus::TimedOut);
		}
		if (ControlStatus.PendingCount)
		{
			return ActionResultSendStatus::Deferred;
		}

		xr_array<u8, Wire::ActionResultFrameSize> Frame;
		const auto Size = Wire::EncodeActionResult({Identity, NextMessageSequence, Body, Pending->Result}, Frame);
		if (!Size)
		{
			return Stop(ActionResultSendStatus::InvalidSource);
		}
		const auto Attempt = Send(xr_span<const u8>(Frame).first(*Size));
		if (Attempt == ReliableSendAttempt::Backpressured)
		{
			return ActionResultSendStatus::Deferred;
		}
		if (Attempt != ReliableSendAttempt::Accepted)
		{
			return Stop(ActionResultSendStatus::TransportFailed);
		}
		++NextMessageSequence;
		if (!Results.ConfirmSubmission(*Pending))
		{
			return Stop(ActionResultSendStatus::InvalidSource);
		}
		WaitingSince.reset();
		return ActionResultSendStatus::Submitted;
	}

private:
	ActionResultSendStatus Stop(ActionResultSendStatus Reason) noexcept
	{
		Failure = Reason;
		return Reason;
	}

	const JoinIdentity Identity;
	const EntityRef Body;
	const u64 MaxWaitMs;
	std::optional<u64> WaitingSince;
	std::optional<ActionResultSendStatus> Failure;
};
}

