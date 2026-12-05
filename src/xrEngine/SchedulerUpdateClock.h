#pragma once

#include "../xrCore/ScalarTypes.h"

#include <optional>

// Scheduler deadlines and elapsed times stay in the same time domain across a worker handoff.
class SchedulerUpdateClock
{
public:
	[[nodiscard]] std::optional<u32> FrameUpdateTime(u32 Now) const noexcept
	{
		return FixedTime ? std::nullopt : std::optional(Now + FrameOffset);
	}

	[[nodiscard]] u32 CurrentTime(u32 Now) const noexcept { return FixedTime.value_or(Now + FrameOffset); }

	[[nodiscard]] bool BeginFixedStep(u32 Now) noexcept
	{
		if (FixedTime)
		{
			return false;
		}
		FixedTime = CurrentTime(Now);
		return true;
	}

	[[nodiscard]] std::optional<u32> AdvanceFixedStep(u32 Elapsed) noexcept
	{
		if (FixedTime)
		{
			*FixedTime += Elapsed;
		}
		return FixedTime;
	}

	void EndFixedStep(u32 Now) noexcept
	{
		if (FixedTime)
		{
			FrameOffset = *FixedTime - Now;
			FixedTime.reset();
		}
	}

private:
	std::optional<u32> FixedTime;
	u32 FrameOffset = 0;
};

