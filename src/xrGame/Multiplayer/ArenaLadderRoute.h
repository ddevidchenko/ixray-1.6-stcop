#pragma once

#include "ArenaLadderAttachment.h"

#include <algorithm>
#include <memory_resource>
#include <queue>
#include <unordered_map>
#include <vector>

namespace Multiplayer::ArenaLadders
{
// Expand supplies eligible directed neighbors and their positive costs. Estimate must
// be a consistent lower bound (zero is valid). A budget miss returns no partial route.
template <class State, class Path, class Goal, class KeyOf, class Expand, class Estimate>
RouteResult FindRouteTo(State Start, u32 NodeBudget, Path& Out, Goal AtGoal, KeyOf StateKey, Expand Neighbors, Estimate Heuristic)
{
	using Id = decltype(StateKey(Start));
	struct Previous
	{
		Id Parent;
		State Arrival;
		f32 Cost;
	};
	struct Candidate
	{
		Id Key;
		f32 Cost;
		f32 Priority;
	};
	const auto Compare = [](const Candidate& A, const Candidate& B)
	{
		if (A.Priority != B.Priority)
		{
			return A.Priority > B.Priority;
		}
		return A.Key > B.Key;
	};

	Out.clear();
	if (!NodeBudget)
	{
		return RouteResult::BudgetExceeded;
	}
	std::pmr::monotonic_buffer_resource Storage;
	std::pmr::unordered_map<Id, Previous> Visited{&Storage};
	std::priority_queue<Candidate, std::pmr::vector<Candidate>, decltype(Compare)> Queue(
		Compare, std::pmr::vector<Candidate>{&Storage});
	const Id StartKey = StateKey(Start);
	Visited.emplace(StartKey, Previous{StartKey, Start, 0.f});
	Queue.push({StartKey, 0.f, Heuristic(Start)});

	while (!Queue.empty())
	{
		const auto Current = Queue.top();
		Queue.pop();
		const auto& Reached = Visited.at(Current.Key);
		if (Reached.Cost != Current.Cost)
		{
			continue;
		}
		if (AtGoal(Reached.Arrival))
		{
			for (Id Vertex = Current.Key; Vertex != StartKey;)
			{
				const auto& From = Visited.at(Vertex);
				Out.push_back(From.Arrival);
				Vertex = From.Parent;
			}
			Out.push_back(Start);
			std::reverse(Out.begin(), Out.end());
			return RouteResult::Found;
		}

		bool LimitReached = false;
		Neighbors(Reached.Arrival, [&](State Edge, f32 Cost)
		{
			const f32 Total = Current.Cost + Cost;
			const Id Next = StateKey(Edge);
			const auto Existing = Visited.find(Next);
			if (Existing == Visited.end())
			{
				if (Visited.size() == NodeBudget)
				{
					LimitReached = true;
					return;
				}
				Visited.emplace(Next, Previous{Current.Key, Edge, Total});
			}
			else
			{
				if (Existing->second.Cost <= Total)
				{
					return;
				}
				Existing->second = {Current.Key, Edge, Total};
			}
			Queue.push({Next, Total, Total + Heuristic(Edge)});
		});
		if (LimitReached)
		{
			return RouteResult::BudgetExceeded;
		}
	}
	return RouteResult::Unreachable;
}

template <class Path, class Expand, class Estimate>
RouteResult FindRoute(u32 Start, u32 Goal, u32 NodeBudget, Path& Out, Expand Neighbors, Estimate Heuristic)
{
	return FindRouteTo(Step{Start}, NodeBudget, Out, [&](Step Item) { return Item.Vertex == Goal; },
		[](Step Item) { return Item.Vertex; },
		[&](Step Item, auto Visit) { Neighbors(Item.Vertex, Visit); },
		[&](Step Item) { return Heuristic(Item.Vertex); });
}
}
