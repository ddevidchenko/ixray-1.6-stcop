#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer::LiveObjects
{
inline constexpr u16 InvalidId = u16(-1);

// The level's simulation lane serializes these operations. The store is the
// source of truth for live parent links and IDs, including scheduled removals.
template <class Store>
bool Attach(Store& Objects, u16 ChildId, u16 ParentId)
{
	auto* Child = Objects.Find(ChildId);
	auto* Parent = Objects.Find(ParentId);
	if (!Child || !Parent || Child == Parent || Objects.IsDestroying(*Child) || Objects.IsDestroying(*Parent))
	{
		return false;
	}
	if (auto* Current = Objects.ParentOf(*Child))
	{
		return Current == Parent;
	}

	// Limit traversal to the distinct usable IDs, even if an existing link is corrupt.
	u32 Ancestors = 0;
	for (auto* Ancestor = Parent; Ancestor; Ancestor = Objects.ParentOf(*Ancestor))
	{
		if (Ancestor == Child || ++Ancestors > InvalidId)
		{
			return false;
		}
	}
	return Objects.Attach(*Parent, *Child);
}

template <class Store>
bool Remove(Store& Objects, u16 Id)
{
	auto* Object = Objects.Find(Id);
	if (!Object)
	{
		return false;
	}
	if (Objects.IsDestroying(*Object))
	{
		return true;
	}
	if (Objects.HasChildren(*Object))
	{
		return false;
	}
	if (auto* Parent = Objects.ParentOf(*Object); Parent && !Objects.DetachForRemoval(*Parent, *Object))
	{
		return false;
	}
	Objects.ScheduleRemoval(*Object);
	return true;
}

template <class Store, class Record>
bool Spawn(Store& Objects, Record& Entry, u16 Id, u16 ParentId, bool Phantom)
{
	if (Phantom || Id == InvalidId || Objects.Find(Id))
	{
		return false;
	}
	if (ParentId != InvalidId)
	{
		auto* Parent = Objects.Find(ParentId);
		if (!Parent || Objects.IsDestroying(*Parent))
		{
			return false;
		}
	}

	auto* Object = Objects.Spawn(Entry);
	if (!Object)
	{
		return false;
	}
	if (ParentId != InvalidId && !Attach(Objects, Id, ParentId))
	{
		Objects.ScheduleRemoval(*Object);
		return false;
	}
	return true;
}
}

