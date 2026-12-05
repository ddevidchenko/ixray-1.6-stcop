#pragma once

#include "../../xrCore/ScalarTypes.h"

class AnimationTrackClock
{
public:
	void SetFixedPlayback(bool Enabled, u32 FrameTime) noexcept
	{
		if (FixedPlayback != Enabled)
		{
			FixedPlayback = Enabled;
			LastFrameTime = FrameTime;
			LastTick = 0;
		}
	}

	template <class Advance>
	[[nodiscard]] bool AdvanceFrame(u32 FrameTime, Advance Update)
	{
		if (FixedPlayback || FrameTime == LastFrameTime)
		{
			return false;
		}

		// Blend callbacks can start another blend and ask for a frame update again.
		const u32 Previous = LastFrameTime;
		LastFrameTime = FrameTime;
		if (Update(FrameTime - Previous))
		{
			return true;
		}

		if (!FixedPlayback && LastFrameTime == FrameTime)
		{
			LastFrameTime = Previous;
		}
		return false;
	}

	template <class Advance>
	[[nodiscard]] bool AdvanceTick(u64 Tick, Advance Update)
	{
		if (!FixedPlayback || Tick <= LastTick)
		{
			return false;
		}

		LastTick = Tick;
		Update();
		return true;
	}

private:
	u32 LastFrameTime = 0;
	u64 LastTick = 0;
	bool FixedPlayback = false;
};

