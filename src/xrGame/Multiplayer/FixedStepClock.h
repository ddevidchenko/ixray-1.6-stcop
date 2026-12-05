#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <chrono>

namespace Multiplayer
{
class FixedStepClock
{
public:
	using Duration = std::chrono::nanoseconds;
	static constexpr Duration Period = std::chrono::milliseconds{20};

	struct Update
	{
		u32 ExecutedTicks = 0;
		u64 CompletedTick = 0;
		Duration RemainingDebt{};
		Duration OverloadPause{};

		bool operator==(const Update&) const = default;
	};

private:
	friend class AuthoritativeMap;

	static constexpr u32 MaxTicksPerUpdate = 4;
	static constexpr Duration MaxDebt = Period * 8;

	template <class Step, class Publish>
	Update Advance(Duration Elapsed, Step AdvanceTick, Publish& PublishTick)
	{
		const auto Accepted = std::min(Elapsed, MaxDebt - Debt);
		Debt += Accepted;
		u32 ExecutedTicks = 0;
		while (ExecutedTicks < MaxTicksPerUpdate && Debt >= Period)
		{
			if (!AdvanceTick(CompletedTick + 1))
			{
				break;
			}
			Debt -= Period;
			++CompletedTick;
			++ExecutedTicks;
			PublishTick(CompletedTick);
		}
		return {ExecutedTicks, CompletedTick, Debt, Elapsed - Accepted};
	}

	void ClearDebt() noexcept { Debt = {}; }

	Duration Debt{};
	u64 CompletedTick = 0;
};
}

