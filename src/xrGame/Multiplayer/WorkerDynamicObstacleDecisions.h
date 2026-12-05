#pragma once

#include "AuthoritativeMap.h"
#include "WorkerCombatScores.h"

#include <algorithm>
#include <map>
#include <vector>

namespace Multiplayer
{
struct WorkerDynamicObstacleDecision
{
	bool Wait = false;
	std::vector<WorkerCombatant> Candidates;
};

class WorkerDynamicObstacleDecisions
{
public:
	template <class Stage, class Gather, class Follow>
	[[nodiscard]] bool Run(const AuthoritativeMap& Authority, xr_span<const WorkerCombatant> Roster,
		Stage StageRoute, Gather GatherConflicts, Follow FollowRoute)
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Prepare || Phase->Tick <= StartedTick)
		{
			return false;
		}
		StartedTick = Phase->Tick;
		Entries.clear();
		for (const auto& Life : Roster)
		{
			if (StageRoute(Life))
			{
				Entries.try_emplace(Life.Id, Life.Birth);
			}
		}
		GatherConflicts([this](WorkerCombatant First, WorkerCombatant Second) {
			return AddConflict(First, Second);
		});
		if (Authority.ActiveTickPhase() != Phase)
		{
			return false;
		}
		ResolveConflicts();
		PublishedTick = StartedTick;
		for (const auto& Life : Roster)
		{
			FollowRoute(Life);
		}
		return true;
	}

	// The view is valid for this Prepare pass, until the next Run.
	[[nodiscard]] const WorkerDynamicObstacleDecision* Find(const AuthoritativeMap& Authority, WorkerCombatant Life) const noexcept
	{
		if (Authority.ActiveTickPhase() != TickPhaseContext{TickPhase::Prepare, PublishedTick})
		{
			return nullptr;
		}
		const auto It = Entries.find(Life.Id);
		return It != Entries.end() && It->second.Birth == Life.Birth ? &It->second.Decision : nullptr;
	}

private:
	struct Entry
	{
		u64 Birth;
		WorkerDynamicObstacleDecision Decision{};
	};

	bool AddConflict(WorkerCombatant First, WorkerCombatant Second)
	{
		const auto A = Entries.find(First.Id);
		const auto B = Entries.find(Second.Id);
		if (First.Id == Second.Id || A == Entries.end() || B == Entries.end() ||
			A->second.Birth != First.Birth || B->second.Birth != Second.Birth)
		{
			return false;
		}
		auto& Conflicts = A->second.Decision.Candidates;
		if (std::ranges::find(Conflicts, Second) == Conflicts.end())
		{
			Conflicts.push_back(Second);
			B->second.Decision.Candidates.push_back(First);
		}
		return true;
	}

	void ResolveConflicts()
	{
		// A passing route makes later conflicting routes wait in object ID order.
		for (const auto& [Id, Route] : Entries)
		{
			if (Route.Decision.Wait)
			{
				continue;
			}
			for (const auto& Other : Route.Decision.Candidates)
			{
				if (Other.Id > Id)
				{
					Entries.find(Other.Id)->second.Decision.Wait = true;
				}
			}
		}
		for (auto& Pair : Entries)
		{
			auto& Decision = Pair.second.Decision;
			if (Decision.Wait)
			{
				Decision.Candidates.clear();
			}
			else
			{
				std::ranges::sort(Decision.Candidates, {}, &WorkerCombatant::Id);
			}
		}
	}

	std::map<u16, Entry> Entries;
	u64 StartedTick = 0;
	u64 PublishedTick = 0;
};
}
