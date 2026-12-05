#pragma once

#include "WorkerFixedTickDriver.h"

namespace Multiplayer
{
struct WorkerStalkerSightStep
{
	u64 Tick;
	u32 Milliseconds;
	f32 Seconds;
};

class WorkerStalkerSight
{
public:
	template <class Roster, class Sync, class History, class Animate, class Aim, class Capture>
	[[nodiscard]] bool Run(const AuthoritativeMap& Authority, u64 Tick, const Roster& Lives, Sync SyncPosition,
		History CaptureTargetPositions, Animate AdvanceAnimation, Aim AdvanceAim, Capture CaptureMuzzle) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || Phase->Tick != Tick || Tick <= LastTick)
		{
			return false;
		}

		LastTick = Tick;
		const WorkerStalkerSightStep Step{Tick, static_cast<u32>(Tick * WorkerFixedTickDriver::TickMilliseconds),
			WorkerFixedTickDriver::TickSeconds};
		for (const auto& Life : Lives)
		{
			SyncPosition(Life);
		}
		CaptureTargetPositions();
		for (const auto& Life : Lives)
		{
			if (AdvanceAnimation(Life, Step) && AdvanceAim(Life, Step))
			{
				CaptureMuzzle(Life);
			}
		}
		return true;
	}

private:
	u64 LastTick = 0;
};
}

