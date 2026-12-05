#pragma once

#include "../xrCore/ScalarTypes.h"

#include <optional>

class ActionDeadline
{
public:
	void Start(u32 FrameTime, std::optional<u64> SimulationTime) noexcept
	{
		FrameStartedAt = FrameTime;
		SimulationStartedAt = SimulationTime;
	}

	[[nodiscard]] u32 StartFrameTime() const noexcept { return FrameStartedAt; }

	[[nodiscard]] bool StartedThisTurn(u32 FrameTime, std::optional<u64> SimulationTime) const noexcept
	{
		return SimulationStartedAt ? SimulationTime == SimulationStartedAt : FrameTime == FrameStartedAt;
	}

	[[nodiscard]] bool Reached(u32 FrameTime, std::optional<u64> SimulationTime, u32 Duration) const noexcept
	{
		if (SimulationStartedAt)
		{
			return SimulationTime && *SimulationTime >= *SimulationStartedAt && *SimulationTime - *SimulationStartedAt >= Duration;
		}
		// Frame actions use the engine's existing 32-bit deadline.
		return FrameStartedAt + Duration <= FrameTime;
	}

private:
	u32 FrameStartedAt = 0;
	std::optional<u64> SimulationStartedAt;
};

