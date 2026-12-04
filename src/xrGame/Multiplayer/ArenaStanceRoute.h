#pragma once

#include "ArenaLadderRoute.h"
#include "ArenaNavigationPackage.h"
#include "ArenaRouteTypes.h"
#include "../../xrPhysics/PHNPCStance.h"

namespace Multiplayer::ArenaNavigation
{
// Bind the admitted pose to the live body, then restrict crouch use to a baked
// envelope that contains the configured NPC collision shape for that pose.
inline std::optional<RouteRequest> BindStanceRequest(RouteRequest Request, const std::optional<StanceProfile>& Baked,
	const std::optional<NPCStance::BodyProfile>& Body)
{
	using enum RoutePose;
	const bool NeedsCrouch = Request.StartPose == Crouching || Request.GoalPose == Crouching;
	if (!Baked)
	{
		Request.CanCrouch = false;
		return NeedsCrouch ? std::nullopt : std::optional{Request};
	}
	if (!Body || !ValidStanceProfile(*Baked))
	{
		return {};
	}
	const auto Fits = [](NPCStance::Dimensions Dimensions, const NPCStance::Shape& Shape, const StanceClearance& Clearance)
	{
		return NPCStance::ValidDimensions(Dimensions, Shape) &&
			Shape.WheelRadius <= Clearance.HalfWidth && Shape.ClearanceHeight() <= Clearance.Height;
	};
	const auto StandShape = NPCStance::CharacterShape(Body->Standing);
	const auto CrouchShape = NPCStance::CharacterShape(Body->Crouching);
	if (!Fits(Body->Standing, StandShape, Baked->Standing) ||
		Body->Current != (Request.StartPose == Standing ? StandShape : CrouchShape))
	{
		return {};
	}
	Request.CanCrouch = Request.CanCrouch && Fits(Body->Crouching, CrouchShape, Baked->Crouching);
	return NeedsCrouch && !Request.CanCrouch ? std::nullopt : std::optional{Request};
}

inline std::optional<NPCStance::Dimensions> BoundStanceTarget(RoutePose Target, const std::optional<StanceProfile>& Baked,
	const std::optional<NPCStance::BodyProfile>& Body)
{
	const auto From = Target == RoutePose::Standing ? RoutePose::Crouching : RoutePose::Standing;
	const auto Bound = BindStanceRequest({0, 0, From, Target, true}, Baked, Body);
	if (!Bound || !Bound->CanCrouch || !Body)
	{
		return {};
	}
	return Target == RoutePose::Standing ? Body->Standing : Body->Crouching;
}

// Walk cost also admits or rejects each directed edge. Ladders are supplied by the
// caller after obstacle, reservation and recovery checks. Costs are in distance units.
template <class Path, class NativeLink, class WalkCost, class Ladders, class Estimate, class CanChange>
ArenaLadders::RouteResult FindStanceRoute(const StanceTable* Stances, const RouteRequest& Request, u32 Budget, Path& Out,
	f32 ChangeCost, NativeLink StandingLink, WalkCost Cost, Ladders LadderEdges, Estimate Heuristic, CanChange ChangeAllowed)
{
	using enum RoutePose;
	const auto Allows = [&](u32 Node, RoutePose Pose)
	{
		if (Node == NoCrouchLink)
		{
			return false;
		}
		return Pose == Standing ? !Stances || Stances->AllowsStanding(Node) :
			Request.CanCrouch && Stances && Stances->AllowsCrouching(Node);
	};
	Out.clear();
	const bool GoalAllowed = Request.GoalPose ? Allows(Request.Goal, *Request.GoalPose) :
		Allows(Request.Goal, Standing) || Allows(Request.Goal, Crouching);
	if (!Allows(Request.Start, Request.StartPose) || !GoalAllowed)
	{
		return ArenaLadders::RouteResult::Unreachable;
	}

	const auto AtGoal = [&](RouteStep Item)
	{
		return Item.Vertex == Request.Goal && (!Request.GoalPose || Item.Pose == *Request.GoalPose);
	};
	const auto Key = [](RouteStep Item) { return u64(Item.Vertex) * 2 + (Item.Pose == Crouching); };
	return ArenaLadders::FindRouteTo(RouteStep{Request.Start, Request.StartPose}, Budget, Out, AtGoal, Key,
		[&](RouteStep From, auto Visit)
		{
			for (u8 Slot = 0; Slot < 4; ++Slot)
			{
				const u32 To = From.Pose == Standing ? StandingLink(From.Vertex, Slot) : Stances->CrouchLink(From.Vertex, Slot);
				if (To != From.Vertex && Allows(To, From.Pose))
				{
					if (const auto Distance = Cost(From.Vertex, To))
					{
						Visit(RouteStep{To, From.Pose, RouteAction::Walk}, *Distance);
					}
				}
			}

			const auto NextPose = From.Pose == Standing ? Crouching : Standing;
			if (Allows(From.Vertex, NextPose) && ChangeAllowed(From.Vertex, NextPose))
			{
				const auto Action = NextPose == Crouching ? RouteAction::Crouch : RouteAction::Stand;
				Visit(RouteStep{From.Vertex, NextPose, Action}, ChangeCost);
			}
			if (From.Pose == Standing)
			{
				LadderEdges(From.Vertex, [&](u32 To, u32 Link, f32 Distance)
				{
					if (Allows(To, Standing))
					{
						Visit(RouteStep{To, Standing, RouteAction::Ladder, Link}, Distance);
					}
				});
			}
		},
		[&](RouteStep Item) { return Heuristic(Item.Vertex); });
}
}

