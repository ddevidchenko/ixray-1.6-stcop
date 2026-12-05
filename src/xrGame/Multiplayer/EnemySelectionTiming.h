#pragma once

#include "PerceptionClock.h"

namespace Multiplayer
{
class EnemySelectionTiming
{
public:
	void RefreshRetention(const PerceptionClock& Clock) noexcept { LastSelectedAt = Clock.Now().Time; }
	void RecordChange(const PerceptionClock& Clock) noexcept { ChangedAt = Clock.Now().Time; }

	[[nodiscard]] u64 LastSelectionTime() const noexcept { return LastSelectedAt; }
	[[nodiscard]] bool HasNewHit(u64 HitTime) const noexcept { return HitTime > ChangedAt; }

	[[nodiscard]] bool HoldSelection(const PerceptionClock& Clock, bool CandidateIsActor, bool PreviousIsActor) const noexcept
	{
		const u64 Elapsed = Clock.Elapsed(ChangedAt);
		if (CandidateIsActor)
		{
			return Elapsed == 0;
		}

		constexpr u32 ActorInertia = 6000;
		constexpr u32 OtherInertia = 3000;
		return Elapsed <= (PreviousIsActor ? ActorInertia : OtherInertia);
	}

private:
	u64 LastSelectedAt = 0;
	u64 ChangedAt = 0;
};

[[nodiscard]] inline bool EnemyRetentionActive(const PerceptionClock& Clock, u64 LastSelection, u32 Duration) noexcept
{
	return Clock.Elapsed(LastSelection) < Duration;
}
}

