#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "LiveObjectLifecycle.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace Multiplayer
{
struct WorkerObjectLink
{
	u16 Id;
	u16 Parent = LiveObjects::InvalidId;
};

enum class WorkerObjectAction { Detach, Remove, Spawn, Attach };
struct WorkerObjectChange
{
	WorkerObjectAction Action;
	u16 Id;
	u16 Parent = LiveObjects::InvalidId;

	bool operator==(const WorkerObjectChange&) const = default;
};

using WorkerObjectPlan = std::vector<WorkerObjectChange>;

namespace WorkerObjectPlanning
{
class Graph
{
public:
	explicit Graph(xr_span<const WorkerObjectLink> Links) : Sorted(Links.begin(), Links.end()) {}

	const WorkerObjectLink* Find(u16 Id) const
	{
		auto It = std::lower_bound(Sorted.begin(), Sorted.end(), Id,
			[](const WorkerObjectLink& Entry, u16 Key) { return Entry.Id < Key; });
		return It != Sorted.end() && It->Id == Id ? &*It : nullptr;
	}

	bool OrderParentsFirst()
	{
		std::ranges::sort(Sorted, {}, &WorkerObjectLink::Id);
		using LiveObjects::InvalidId;
		if ((!Sorted.empty() && Sorted.back().Id == InvalidId) ||
			std::ranges::adjacent_find(Sorted, {}, &WorkerObjectLink::Id) != Sorted.end())
		{
			return false;
		}

		enum class Mark { Unvisited, Visiting, Visited };
		std::vector<Mark> Marks(Sorted.size(), Mark::Unvisited);
		Ordered.reserve(Sorted.size());
		for (const auto& Entry : Sorted)
		{
			const auto First = Ordered.size();
			for (auto* Cursor = &Entry; Cursor;)
			{
				auto& Visit = Marks[static_cast<std::size_t>(Cursor - Sorted.data())];
				if (Visit == Mark::Visited)
				{
					break;
				}
				if (Visit == Mark::Visiting)
				{
					return false;
				}
				Visit = Mark::Visiting;
				Ordered.push_back(Cursor);
				if (Cursor->Parent == InvalidId)
				{
					break;
				}
				Cursor = Find(Cursor->Parent);
				if (!Cursor)
				{
					return false;
				}
			}

			auto Begin = Ordered.begin() + static_cast<std::ptrdiff_t>(First);
			std::reverse(Begin, Ordered.end());
			for (auto It = Begin; It != Ordered.end(); ++It)
			{
				Marks[static_cast<std::size_t>(*It - Sorted.data())] = Mark::Visited;
			}
		}
		return true;
	}

	const auto& ParentFirst() const { return Ordered; }

private:
	std::vector<WorkerObjectLink> Sorted;
	std::vector<const WorkerObjectLink*> Ordered;
};
}

inline std::optional<WorkerObjectPlan> PlanWorkerObjects(xr_span<const WorkerObjectLink> Live,
	xr_span<const WorkerObjectLink> Registry, xr_span<const u16> Retired)
{
	using enum WorkerObjectAction;
	using LiveObjects::InvalidId;
	WorkerObjectPlanning::Graph Old(Live);
	WorkerObjectPlanning::Graph Next(Registry);
	if (!Old.OrderParentsFirst() || !Next.OrderParentsFirst())
	{
		return std::nullopt;
	}

	std::vector<u16> RetiredIds(Retired.begin(), Retired.end());
	std::ranges::sort(RetiredIds);
	const auto Reused = [&](u16 Id) { return std::ranges::binary_search(RetiredIds, Id); };

	WorkerObjectPlan Plan;
	for (auto It = Old.ParentFirst().rbegin(); It != Old.ParentFirst().rend(); ++It)
	{
		const auto& Entry = **It;
		const auto* Desired = Next.Find(Entry.Id);
		if (!Desired || Reused(Entry.Id))
		{
			Plan.push_back({Remove, Entry.Id});
		}
		else if (Entry.Parent != InvalidId && (Entry.Parent != Desired->Parent || Reused(Entry.Parent)))
		{
			Plan.push_back({Detach, Entry.Id});
		}
	}

	for (const auto* Entry : Next.ParentFirst())
	{
		const auto* Previous = Old.Find(Entry->Id);
		if (!Previous || Reused(Entry->Id))
		{
			Plan.push_back({Spawn, Entry->Id, Entry->Parent});
		}
		else if (Entry->Parent != InvalidId && (Entry->Parent != Previous->Parent || Reused(Entry->Parent)))
		{
			Plan.push_back({Attach, Entry->Id, Entry->Parent});
		}
	}
	return Plan;
}
}

