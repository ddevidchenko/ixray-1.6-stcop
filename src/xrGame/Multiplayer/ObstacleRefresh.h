#pragma once

#include "PerceptionClock.h"

#include <optional>

namespace Multiplayer
{
inline constexpr float NearObstacleRefreshRadius = 2.f;
inline constexpr float WideObstacleRefreshRadius = 100.f;
inline constexpr u32 WideObstacleRefreshInterval = 1000;

[[nodiscard]] inline float FrameObstacleRefreshRadius(u32 FrameTime) noexcept
{
	// Preserve the radius boundary used by frame-owned obstacle queries.
	constexpr u32 FrameWideRefreshThreshold = 1002;
	return FrameTime < FrameWideRefreshThreshold ? NearObstacleRefreshRadius : WideObstacleRefreshRadius;
}

class WorkerObstacleRefresh
{
public:
	[[nodiscard]] float Radius(const PerceptionClock& Clock) noexcept
	{
		if (!Clock.SimulationTime() || Clock.Elapsed(LastWideScan) < WideObstacleRefreshInterval)
		{
			return NearObstacleRefreshRadius;
		}

		LastWideScan = Clock.Now().Time;
		return WideObstacleRefreshRadius;
	}

	[[nodiscard]] std::optional<float> TryCandidateRadius(const PerceptionClock& Clock, bool HasCandidates) noexcept
	{
		if (!HasCandidates)
		{
			return std::nullopt;
		}
		return Radius(Clock);
	}

private:
	u64 LastWideScan = 0;
};
}
