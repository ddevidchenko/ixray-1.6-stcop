#pragma once

#include "ArenaLadderTraversal.h"
#include "ArenaMovement.h"
#include "ArenaNavigationPackage.h"
#include "../../xrPhysics/PHNPCStance.h"
#include "../../xrCore/LocatorAPI.h"

class CClimableObject;
class CPHMovementControl;
class CRestrictedObject;
class ILevelGraph;

namespace Multiplayer
{
namespace ArenaNavigation
{
struct RouteStep;
}

class ArenaLadderNavigation
{
	struct Binding
	{
		xr_string Name;
		xr_vector<u16> Objects;
		ArenaLadders::Reservation Reservation;
		u32 Revision = 0;
	};

public:
	struct Edge
	{
		u32 BindingId;
		ArenaLadders::Direction Travel;
		u32 Entry;
		u32 Exit;
		f32 Cost;
	};

	ArenaLadderNavigation(const ILevelGraph& Grid, u64 Generation) : Grid(Grid), MapGeneration(Generation) {}

	bool Load(xr_string_view Map, xr_string_view Version, xr_span<const u8> GridBytes);
	u64 Generation() const { return MapGeneration; }
	u32 BindingRevision(u32 Index) const { return Bindings[Links[Index].BindingId].Revision; }
	void Register(const CClimableObject& Ladder);
	void Unregister(const CClimableObject& Ladder);
	const Edge& Link(u32 Index) const { return Links[Index]; }

	CClimableObject* Resolve(u32 Index, u16 Owner) const;
	bool Acquire(u32 Index, u16 Owner);
	void Release(u32 Index, u16 Owner);
	bool SameLadder(u32 First, u32 Second) const;
	bool Plan(const CRestrictedObject& Restrictions, const CPHMovementControl& Physics, u16 Owner,
		u32 Start, u32 Goal, std::optional<ArenaNavigation::RoutePose> LastApplied, u32 Budget,
		const ArenaMovement::Recovery& Recovery, u32 Now, xr_vector<ArenaNavigation::RouteStep>& Path) const;
	bool HasStanceProfile() const { return Stances && Stances->Profile().has_value(); }
	std::optional<NPCStance::Dimensions> StanceTarget(u32 Node, ArenaNavigation::RoutePose Target,
		const std::optional<NPCStance::BodyProfile>& Body) const;
	u32 ProjectWalkVertex(const Fvector& Feet, f32 VerticalTolerance = ArenaMovement::WalkVerticalTolerance) const;
	bool AllowsStandingSpawn(u32 Node) const;
	std::optional<ArenaNavigation::StanceClearance> BakedStandingClearance() const;
	bool AtLanding(u32 Node, const Fvector& Position) const;

private:
	const ILevelGraph& Grid;
	u64 MapGeneration;
	xr_vector<Binding> Bindings;
	xr_vector<Edge> Links;
	xr_unique_ptr<CReaderGuarded> StanceReader;
	std::optional<ArenaNavigation::StanceTable> Stances;
};
}
