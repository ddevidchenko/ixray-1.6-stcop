#pragma once

#include "WorkerFixedTickDriver.h"

#include <algorithm>

namespace Multiplayer
{
// Runs worker-owned monsters once per fixed tick. Prepare collects the roster in ID order and steers each monster.
// PoseHistory publishes the solved poses of the roster steered on the same tick, then fires its animation events once
// every other creature's pose of that tick is solved too. Each callback rechecks its life, because an earlier monster
// can retire a later one.
class WorkerMonsterTicks
{
public:
	template <class Roster, class Collect, class Steer>
	[[nodiscard]] bool Prepare(const AuthoritativeMap& Authority, Roster& Lives, Collect CollectLives, Steer SteerLife)
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Prepare || Phase->Tick <= PreparedTick)
		{
			return false;
		}

		PreparedTick = Phase->Tick;
		Lives.clear();
		CollectLives(Lives);
		std::ranges::sort(Lives, {}, [](const auto& Life) { return Life.Id; });
		for (const auto& Life : Lives)
		{
			SteerLife(Life);
		}
		return true;
	}

	template <class Roster, class Pose>
	[[nodiscard]] bool Publish(const AuthoritativeMap& Authority, u64 Tick, const Roster& Lives, Pose PublishPose)
	{
		if (Authority.ActiveTickPhase() != TickPhaseContext{TickPhase::PoseHistory, Tick} || Tick != PreparedTick ||
			Tick <= PublishedTick)
		{
			return false;
		}

		PublishedTick = Tick;
		for (const auto& Life : Lives)
		{
			PublishPose(Life);
		}
		return true;
	}

	template <class Roster, class Fire>
	[[nodiscard]] bool FireEvents(const AuthoritativeMap& Authority, u64 Tick, const Roster& Lives, Fire FireLife)
	{
		if (Authority.ActiveTickPhase() != TickPhaseContext{TickPhase::PoseHistory, Tick} || Tick != PublishedTick ||
			Tick <= FiredTick)
		{
			return false;
		}

		FiredTick = Tick;
		for (const auto& Life : Lives)
		{
			FireLife(Life);
		}
		return true;
	}

private:
	u64 PreparedTick = 0;
	u64 PublishedTick = 0;
	u64 FiredTick = 0;
};
}
