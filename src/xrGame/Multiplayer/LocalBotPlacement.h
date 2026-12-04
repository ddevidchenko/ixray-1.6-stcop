#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include "LocalBotMatch.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_set>
#include <vector>

namespace Multiplayer::LocalBotMatch
{
struct Point
{
	f32 X, Y, Z;

	bool operator==(const Point&) const = default;
};

struct Anchor
{
	u32 Node;
	Point Feet;
};

struct WalkNode
{
	Point Feet;
	xr_array<u32, 4> Links;
};

struct SpawnSlot
{
	std::optional<std::size_t> Source;
	u32 Node;
	Point Feet;
	bool Authored;

	bool operator==(const SpawnSlot&) const = default;
};

struct Separation
{
	f32 Horizontal;
	f32 Vertical;
};

inline std::optional<std::vector<SpawnSlot>> PlanSpawns(u32 Count, xr_span<const Anchor> Anchors, xr_span<const Point> Reserved, Separation Clearance, u32 Budget, const auto& StandingNode, xr_span<const u32> FallbackNodes = {})
{
	if (!ValidBotCount(Count) || !(Clearance.Horizontal > 0.f) || !(Clearance.Vertical > 0.f))
	{
		return {};
	}
	const auto Finite = [](Point Feet)
	{
		return std::isfinite(Feet.X) && std::isfinite(Feet.Y) && std::isfinite(Feet.Z);
	};
	std::vector<SpawnSlot> Slots;
	Slots.reserve(Count);
	const auto Free = [&](u32 Node, Point Feet)
	{
		const auto Conflicts = [&](Point Other)
		{
			const auto Dx = Feet.X - Other.X;
			const auto Dz = Feet.Z - Other.Z;
			return std::abs(Feet.Y - Other.Y) < Clearance.Vertical &&
				   Dx * Dx + Dz * Dz < Clearance.Horizontal * Clearance.Horizontal;
		};
		return !std::any_of(Reserved.begin(), Reserved.end(), Conflicts) &&
			   !std::any_of(Slots.begin(), Slots.end(), [&](const SpawnSlot& Slot)
							{ return Slot.Node == Node || Conflicts(Slot.Feet); });
	};

	struct Candidate
	{
		u32 Node;
		WalkNode Walk;
	};
	std::vector<Candidate> Pending;
	std::unordered_set<u32> Visited;
	std::optional<std::size_t> FirstSource;
	for (std::size_t Index = 0; Index < Anchors.size(); ++Index)
	{
		const auto& Anchor = Anchors[Index];
		const auto Stand = StandingNode(Anchor.Node);
		if (!Stand || !Finite(Stand->Feet) || !Finite(Anchor.Feet))
		{
			continue;
		}
		if (!FirstSource)
		{
			FirstSource = Index;
		}
		if (Free(Anchor.Node, Anchor.Feet))
		{
			Slots.push_back({Index, Anchor.Node, Anchor.Feet, true});
			if (Slots.size() == Count)
			{
				return Slots;
			}
		}
		if (Pending.size() < Budget && Visited.insert(Anchor.Node).second)
		{
			Pending.push_back({Anchor.Node, *Stand});
		}
	}

	if (!FirstSource)
	{
		for (u32 Node : FallbackNodes)
		{
			if (Pending.size() >= Budget)
			{
				break;
			}
			const auto Stand = StandingNode(Node);
			if (Stand && Finite(Stand->Feet) && Visited.insert(Node).second)
			{
				Pending.push_back({Node, *Stand});
			}
		}
	}

	// Follow reciprocal standing edges so a generated bot can return to the start area.
	for (std::size_t Index = 0; Index < Pending.size(); ++Index)
	{
		const auto [From, Walk] = Pending[Index];
		if (Free(From, Walk.Feet))
		{
			Slots.push_back({FirstSource, From, Walk.Feet, false});
			if (Slots.size() == Count)
			{
				return Slots;
			}
		}
		for (u32 To : Walk.Links)
		{
			if (Pending.size() >= Budget || Visited.contains(To))
			{
				continue;
			}
			const auto Next = StandingNode(To);
			if (Next && Finite(Next->Feet) && std::find(Next->Links.begin(), Next->Links.end(), From) != Next->Links.end())
			{
				Visited.insert(To);
				Pending.push_back({To, *Next});
			}
		}
	}
	return {};
}
} // namespace Multiplayer::LocalBotMatch

