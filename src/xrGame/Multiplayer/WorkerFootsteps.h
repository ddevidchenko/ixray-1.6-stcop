#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <bit>
#include <limits>

namespace Multiplayer
{
inline constexpr u32 WorkerFootstepMaxLegs = 4;

struct WorkerFootstepMarker
{
	u32 Foot;
	f32 Phase;
	f32 Power;
};

struct WorkerFootstepTrackPosition
{
	u32 Playback;
	u32 Loops;
	f32 Seconds;
};

template <class Emit>
void CollectWorkerFootsteps(const WorkerFootstepTrackPosition& Before, const WorkerFootstepTrackPosition& After,
	f32 Duration, u8 Cycles, xr_span<const WorkerFootstepMarker> Markers, Emit Play)
{
	const auto Finite = [](f32 Value) {
		static_assert(std::numeric_limits<f32>::is_iec559);
		const volatile u32 Bits = std::bit_cast<u32>(Value);
		return (Bits & 0x7f800000u) != 0x7f800000u;
	};
	const u32 LoopsCrossed = After.Loops - Before.Loops;
	if (Before.Playback != After.Playback || LoopsCrossed > 1 || Cycles == 0 || Markers.size() > WorkerFootstepMaxLegs ||
		!Finite(Duration) || Duration <= 0.f || !Finite(Before.Seconds) || !Finite(After.Seconds) ||
		Before.Seconds < 0.f || After.Seconds < 0.f || Before.Seconds > Duration || After.Seconds > Duration ||
		(LoopsCrossed == 0 && After.Seconds <= Before.Seconds))
	{
		return;
	}

	xr_array<WorkerFootstepMarker, WorkerFootstepMaxLegs> Ordered{};
	u32 Count = 0;
	for (const auto& Marker : Markers)
	{
		if (Finite(Marker.Phase) && Marker.Phase >= 0.f && Marker.Phase <= 1.f && Finite(Marker.Power))
		{
			Ordered[Count++] = Marker;
		}
	}
	std::sort(Ordered.begin(), Ordered.begin() + Count, [](const auto& Left, const auto& Right) {
		return Left.Phase == Right.Phase ? Left.Foot < Right.Foot : Left.Phase < Right.Phase;
	});

	const auto Cross = [&](f32 Start, f32 End) {
		if (End <= Start)
		{
			return;
		}
		for (u32 Cycle = 0; Cycle < Cycles; ++Cycle)
		{
			for (u32 Index = 0; Index < Count; ++Index)
			{
				const auto& Marker = Ordered[Index];
				const f32 At = Duration * ((static_cast<f32>(Cycle) + Marker.Phase) / static_cast<f32>(Cycles));
				// A zero mark belongs to the first forward sample of its playback.
				if ((Start < At || (Start == 0.f && At == 0.f)) && At <= End)
				{
					Play(Marker);
				}
			}
		}
	};
	if (LoopsCrossed)
	{
		Cross(Before.Seconds, Duration);
		Cross(0.f, After.Seconds);
	}
	else
	{
		Cross(Before.Seconds, After.Seconds);
	}
}
}

