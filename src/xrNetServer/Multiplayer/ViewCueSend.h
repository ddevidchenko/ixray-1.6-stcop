#pragma once

#include "SnapshotSendQueue.h"
#include "ViewCueMessage.h"

#include <utility>

namespace Multiplayer::Coop
{
// The peer owner keeps one sender for the bound body. Cues are lossy: a dropped or stale frame is discarded, since a
// late shake misleads more than a missing one.
class ViewCueSend
{
public:
	ViewCueSend(JoinIdentity Identity, EntityRef Body, u64 MaxAgeMs) noexcept : Identity(Identity), Body(Body), MaxAgeMs(MaxAgeMs) {}
	ViewCueSend(const ViewCueSend&) = delete;
	ViewCueSend& operator=(const ViewCueSend&) = delete;

	// Adds a capture's cues for the body. The earliest cues win when the pending frame is full, and the frame ages from
	// its first cue.
	void Stage(const ViewCues& Cues, u64 NowMs) noexcept
	{
		if (Pending.View().empty() && !Cues.View().empty())
		{
			StagedAtMs = NowMs;
		}
		for (const auto& Cue : Cues.View())
		{
			(void)Pending.Record(Cue);
		}
	}

	// Send borrows the frame for one native attempt. An accepted frame consumes the shared message sequence.
	template <class Sender>
		requires std::is_nothrow_invocable_r_v<SnapshotSendAttempt, Sender&, xr_span<const u8>>
	[[nodiscard]] SnapshotSendResult SubmitNext(u32& NextMessageSequence, u64 NowMs, Sender&& Send) noexcept
	{
		if (Pending.View().empty())
		{
			return SnapshotSendResult::Empty;
		}
		const auto Cues = std::exchange(Pending, {});
		if (NowMs - StagedAtMs >= MaxAgeMs)
		{
			return SnapshotSendResult::Expired;
		}
		xr_array<u8, Wire::MaxViewCuesFrameSize> Frame;
		const auto Size = Wire::EncodeViewCues({Identity, NextMessageSequence, Body, Cues}, Frame);
		if (!Size)
		{
			return SnapshotSendResult::CloseRequired;
		}
		switch (Send(xr_span<const u8>(Frame).first(*Size)))
		{
		case SnapshotSendAttempt::Accepted:
			++NextMessageSequence;
			return SnapshotSendResult::Submitted;
		case SnapshotSendAttempt::Dropped:
			return SnapshotSendResult::Dropped;
		case SnapshotSendAttempt::Failed:
			break;
		}
		return SnapshotSendResult::CloseRequired;
	}

private:
	const JoinIdentity Identity;
	const EntityRef Body;
	const u64 MaxAgeMs;
	ViewCues Pending;
	u64 StagedAtMs = 0;
};
}
