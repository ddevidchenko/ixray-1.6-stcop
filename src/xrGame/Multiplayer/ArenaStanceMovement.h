#pragma once

#include "ArenaMovement.h"
#include "ArenaRouteTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "../../xrPhysics/PHNPCStance.h"

namespace Multiplayer::ArenaMovement
{
using ArenaNavigation::RoutePose;
using ArenaNavigation::RouteStep;

struct WalkLeg
{
	std::size_t Nodes;
	std::optional<RouteStep> Action;
};

inline WalkLeg FirstWalkLeg(xr_span<const RouteStep> Route)
{
	using enum ArenaNavigation::RouteAction;
	for (std::size_t Index = 0; Index < Route.size(); ++Index)
	{
		const auto& Step = Route[Index];
		if (Step.Action != Start && Step.Action != Walk)
		{
			return {Index, Step};
		}
	}
	return {Route.size(), {}};
}

enum class StanceProgress
{
	Idle,
	Waiting,
	Applied,
	Failed,
	LostNode
};

class StanceTransition
{
	static constexpr u32 WaitLimit = 1500;

	std::optional<RouteStep> Pending;
	std::optional<u64> LastSample;
	u32 ArrivedAt = 0;

public:
	void Arm(RouteStep Action)
	{
		Pending = Action;
		LastSample.reset();
	}

	void Arrive(u32 Now, u64 Step)
	{
		if (Pending && !LastSample)
		{
			LastSample = Step;
			ArrivedAt = Now;
		}
	}

	void Clear() { *this = {}; }
	std::optional<RouteStep> Action() const { return Pending; }

	template <class Resize>
	StanceProgress Observe(u32 Now, const BodySample& Sample, bool AtNode, bool Settled, Resize TryResize)
	{
		using enum StanceProgress;
		if (!LastSample)
		{
			return Idle;
		}
		if (Sample.Step <= *LastSample)
		{
			return Waiting;
		}
		LastSample = Sample.Step;
		if (Sample.Grounded && !AtNode)
		{
			Clear();
			return LostNode;
		}
		if (Sample.Grounded && Settled)
		{
			const auto Result = TryResize(Pending->Pose);
			if (Result != NPCStance::Result::Deferred)
			{
				Clear();
				return Result == NPCStance::Result::Applied ? Applied : Failed;
			}
		}
		if (Now - ArrivedAt >= WaitLimit)
		{
			Clear();
			return Failed;
		}
		return Waiting;
	}
};

inline std::optional<ArenaNavigation::RouteRequest> MakeStanceRouteRequest(u32 Start, u32 Goal, bool GoalStanding, const std::optional<NPCStance::BodyProfile>& Body, std::optional<RoutePose> LastApplied)
{
	using enum RoutePose;
	RoutePose From = Standing;
	if (Body)
	{
		const bool MatchesStand = Body->Current == NPCStance::CharacterShape(Body->Standing);
		const bool MatchesCrouch = Body->Current == NPCStance::CharacterShape(Body->Crouching);
		if (!MatchesStand && !MatchesCrouch)
		{
			return {};
		}
		if (MatchesCrouch)
		{
			From = MatchesStand ? LastApplied.value_or(Standing) : Crouching;
		}
	}
	return ArenaNavigation::RouteRequest{Start, Goal, From, GoalStanding ? Standing : Crouching, Body.has_value()};
}
} // namespace Multiplayer::ArenaMovement

