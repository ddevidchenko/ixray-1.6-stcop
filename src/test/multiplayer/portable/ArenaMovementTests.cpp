#include "../../../xrGame/Multiplayer/ArenaMovement.h"
#include "../../../xrGame/Multiplayer/ArenaLadderRoute.h"
#include "../../../xrGame/Multiplayer/ArenaStanceMovement.h"
#include "../../../xrGame/Multiplayer/ArenaStanceRoute.h"
#include "../../../xrPhysics/PHNPCStance.h"

#include <cstdio>
#include <limits>
#include <vector>

namespace ArenaMovementTests
{
using namespace Multiplayer::ArenaMovement;
using namespace Multiplayer::ArenaLadders;

static bool Expect(bool Passed, const char* Description)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Passed;
}

static bool ConfirmedWalking()
{
	WalkController Walk;
	const Point Target{1.f, 0.2f, 0.f};
	const BodySample Start{10, {0.f, 0.f, 0.f}, true};
	Walk.BeginWaypoint(Start.Step);
	bool Ok = Expect(Walk.Observe(100, Start, Target, true, true) == WalkState::Walking,
		"Movement demand alone cannot reach a waypoint.");
	Ok &= Expect(Walk.Observe(101, {10, Target, true}, Target, true, true) == WalkState::Walking,
		"An interpolated or predicted result from the same physics step cannot reach a waypoint.");
	Ok &= Expect(Walk.Observe(110, {11, {1.f, 3.f, 0.f}, true}, Target, true, true) == WalkState::Walking,
		"The floor above the destination cannot complete a path at the same X and Z.");
	Ok &= Expect(Walk.Observe(120, {12, Target, false}, Target, true, true) == WalkState::Walking,
		"An airborne body crossing the projected target cannot reach it.");
	Ok &= Expect(Walk.Observe(130, {13, {1.f, 0.2f, 0.4f}, true}, Target, true, true) == WalkState::Walking,
		"Passing a waypoint along one axis cannot skip the doorway clearance check.");
	Ok &= Expect(Walk.Observe(140, {14, {0.92f, 0.15f, 0.02f}, true}, Target, true, true) == WalkState::Reached,
		"A grounded physics sample on the correct stair tread advances the waypoint.");
	Walk.BeginWaypoint(14);
	Ok &= Expect(Walk.Observe(141, {14, Target, true}, Target, true, true) == WalkState::Walking &&
		Walk.Observe(150, {15, Target, true}, Target, false, true) == WalkState::Reached,
		"Each waypoint needs its own physics sample, including an already occupied destination.");
	return Ok;
}

static bool BlockedWalking()
{
	WalkController Walk;
	const Point Target{1.f, 0.f, 0.f};
	const Point Partial{0.4f, 0.f, 0.f};
	Walk.BeginWaypoint(20);
	Walk.Observe(100, {20, {}, true}, Target, true, true);
	bool Ok = Expect(Walk.Observe(900, {21, Partial, true}, Target, true, true) == WalkState::Walking,
		"Partial movement toward a static obstruction refreshes the progress deadline.");
	Ok &= Expect(Walk.Observe(1800, {22, Partial, true}, Target, true, true) == WalkState::Walking &&
		Walk.Observe(2900, {23, Partial, true}, Target, true, true) == WalkState::Blocked,
		"Repeated contact at the same feet position eventually blocks the edge.");
	Walk.BeginWaypoint(23);
	Ok &= Expect(Walk.Observe(3000, {23, Partial, true}, Target, true, false) == WalkState::Stopped &&
		Walk.Observe(3400, {24, Partial, true}, Target, true, false) == WalkState::Stopped &&
		Walk.Observe(3500, {25, Partial, true}, Target, true, true) == WalkState::Walking &&
		Walk.Observe(3600, {26, Target, true}, Target, true, true) == WalkState::Reached,
		"A door that opens during the grace period can resume on the same edge.");
	Walk.BeginWaypoint(26);
	Ok &= Expect(Walk.Observe(3700, {26, Partial, true}, Target, true, false) == WalkState::Stopped &&
		Walk.Observe(5700, {27, Partial, true}, Target, true, false) == WalkState::Blocked,
		"A persistently closed door uses the same blocked-edge outcome as a crowd or wall.");
	Walk.BeginWaypoint(27);
	Walk.Observe(6000, {27, Partial, true}, Target, true, true);
	Ok &= Expect(Walk.Observe(9000, {27, Partial, true}, Target, true, true) == WalkState::Walking &&
		Walk.Observe(9100, {28, Partial, true}, Target, false, true) == WalkState::Stopped &&
		Walk.Observe(12000, {29, Partial, true}, Target, true, true) == WalkState::Walking,
		"A frozen physics world and an intentional stop do not blacklist a walk edge.");
	Walk.BeginWaypoint(29);
	Walk.Observe(13000, {29, Partial, true}, Target, true, false);
	Ok &= Expect(Walk.Observe(13600, {30, Partial, true}, Target, true, true) == WalkState::Walking &&
		Walk.Observe(14000, {31, Partial, true}, Target, true, false) == WalkState::Stopped &&
		Walk.Observe(14500, {32, Partial, true}, Target, true, true) == WalkState::Blocked,
		"Door state changes cannot extend the grace period without physical progress.");
	return Ok;
}

static bool Replanning()
{
	Recovery Policy;
	Policy.SetRoute(7, 4);
	const auto Plan = [&](u32 Now, bool Bypass, std::vector<Step>& Out)
	{
		return FindRoute(0, 4, 12, Out, [&](u32 From, auto Visit)
		{
			const auto Walk = [&](u32 To)
			{
				if (!Policy.AvoidsWalk(Now, From, To))
				{
					Visit({To}, From == 2 ? 4.f : 1.f);
				}
			};
			if (From == 0)
			{
				Walk(1);
				if (Bypass)
				{
					Walk(2);
				}
			}
			if (From == 1 && !Policy.AvoidsLadder(Now, 5, [](u32 A, u32 B) { return (A / 2) == (B / 2); }))
			{
				Visit({4, 5}, 2.f);
			}
			if (From == 2 && Bypass)
			{
				Walk(4);
			}
		}, [](u32) { return 0.f; });
	};
	std::vector<Step> Path;
	bool Ok = Expect(Plan(100, true, Path) == RouteResult::Found && Path[1].Vertex == 1,
		"The same planner starts with its preferred route.");
	Policy.Reject(100, Segment::Walk(0, 1));
	Ok &= Expect(!Policy.CanPlan(599) && Policy.CanPlan(600) &&
		Plan(600, true, Path) == RouteResult::Found && Path[1].Vertex == 2 &&
		!Policy.AvoidsWalk(600, 1, 0),
		"The active directed walk edge is bypassed after the shared retry delay.");
	Ok &= Expect(Plan(600, false, Path) == RouteResult::Unreachable && Path.empty(),
		"With no bypass the planner cannot route across the blocked edge.");
	Policy.Reject(700, Segment::Ladder(4));
	Ok &= Expect(Policy.AvoidsWalk(1200, 0, 1) &&
		Policy.AvoidsLadder(1200, 5, [](u32 A, u32 B) { return A / 2 == B / 2; }) &&
		!Policy.AvoidsWalk(2700, 0, 1) && Plan(2700, false, Path) == RouteResult::Unreachable &&
		Plan(3200, false, Path) == RouteResult::Found,
		"Ladder failure excludes both directions of that ladder and preserves previous walk exclusions.");
	Policy.SetRoute(7, 4);
	Policy.Reject(3250, {});
	Ok &= Expect(!Policy.CanPlan(3500), "An unreachable query shares the recovery delay without inventing a blocker.");
	Policy.SetRoute(7, 4);
	Ok &= Expect(!Policy.CanPlan(3500), "Repeated movement demand cannot bypass the retry delay.");
	Policy.SetRoute(8, 4);
	Ok &= Expect(Policy.CanPlan(3500) && !Policy.AvoidsWalk(3500, 0, 1),
		"New map generations never reuse old exclusions or retry clocks.");
	Policy.Reject(u32(-200), Segment::Walk(1, 2));
	Ok &= Expect(!Policy.CanPlan(150) && Policy.CanPlan(300) && Policy.AvoidsWalk(300, 1, 2),
		"Temporary recovery survives the simulation clock wrapping.");
	Policy.SetRoute(8, 6);
	Ok &= Expect(Policy.CanPlan(300) && !Policy.AvoidsWalk(300, 1, 2),
		"Changing the goal clears its old recovery state.");
	return Ok;
}

static bool BoundedSteering()
{
	bool Ok = Expect(std::abs(SteeringSpeed(20.f, 2.f, 0.24f, 0.02f) - 6.f) < 0.001f,
		"A faster demand still travels at most half a foot radius per fixed step.");
	Ok &= Expect(SteeringSpeed(2.f, 1.f, 0.24f, 0.02f) == 2.f &&
		SteeringSpeed(3.f, 0.1f, 0.24f, 0.02f) < 1.f,
		"Normal movement uses the requested speed and slows for the waypoint.");
	Ok &= Expect(SteeringSpeed(2.f, 1.f, 0.24f, 0.f) == 0.f,
		"An invalid fixed step cannot issue a movement demand.");
	return Ok;
}

static bool NPCStanceGeometry()
{
	using namespace NPCStance;
	const auto Standing = CharacterShape({.70f, 1.80f, .80f});
	const auto Crouching = CharacterShape({.80f, 1.20f, .80f});
	bool Ok = Expect(std::abs(Standing.WheelRadius - .35f) < .0001f &&
		std::abs(Standing.CylinderHeight - 1.10f) < .0001f &&
		std::abs(Crouching.WheelRadius - .40f) < .0001f &&
		std::abs(Crouching.CylinderHeight - .40f) < .0001f,
		"The NPC uses the smaller horizontal extent as the wheel diameter, even when crouching is wider.");
	const f32 Overlap = .4f * std::sqrt(1.f - 1.f / 1.2f / 1.2f) / 2.f;
	Ok &= Expect(std::abs(Crouching.UpperRadius() - .4f / 1.2f) < .0001f &&
		std::abs(Crouching.ShellLength() - (.4f + Overlap)) < .0001f &&
		std::abs(Crouching.ShellOffset() - (.2f - Overlap)) < .0001f,
		"The probe and live shape share the cylinder and top sphere dimensions.");
	const f32 Floor = -2.f;
	Ok &= Expect(std::abs(WheelCenterY(Floor, Standing) - Floor - .35f) < .0001f &&
		std::abs(WheelCenterY(Floor, Crouching) - Floor - .40f) < .0001f,
		"The wheel center moves up when the radius grows while the feet stay on the same floor.");
	Ok &= Expect(!BlocksContact(0.f, -1.f, 1.f) && !BlocksContact(.005f, 1.f, .003f) &&
		BlocksContact(.02f, 1.f, 0.f), "A tangent surface and shallow ground contact fit. A body sunk into the floor does not.");
	Ok &= Expect(!BlocksStaticMaterial(true, false) && BlocksStaticMaterial(true, true) &&
		BlocksStaticMaterial(false, false), "Passable triangles are ignored unless they are explicit actor obstacles.");
	Ok &= Expect(BlocksContact(.005f, -1.f, 1.f) && BlocksContact(.005f, 0.f, .003f) &&
		BlocksContact(.005f, 1.f, .5f) && BlocksContact(std::numeric_limits<f32>::quiet_NaN(), 1.f, 0.f),
		"The floor tolerance cannot hide ceiling, wall, raised obstacle or malformed contacts.");
	return Ok;
}

static bool NPCStanceTransitions()
{
	using namespace NPCStance;
	constexpr Dimensions Stand{.70f, 1.80f, .70f}, Crouch{.80f, 1.20f, .80f};
	constexpr f32 FeetY = 3.5f;
	Shape Live = CharacterShape(Stand);
	u32 Probes = 0, Commits = 0;
	f32 RightBoundary = .37f, Ceiling = 10.f;
	Transition Stance;
	StepSample Sample{12, 12, 10, true, true};
	const auto Change = [&](Dimensions Target)
	{
		return Stance.TryChange(Sample, Target, Live, [&](const Shape& Candidate)
		{
			++Probes;
			const f32 Top = WheelCenterY(FeetY, Candidate) + Candidate.CylinderHeight + Candidate.UpperRadius();
			return Candidate.WheelRadius > RightBoundary || Top > Ceiling;
		}, [&](const Shape& Candidate)
		{
			++Commits;
			Live = Candidate;
		});
	};

	bool Ok = Expect(Change(Crouch) == Result::Blocked && Live == CharacterShape(Stand) && Probes == 1 && Commits == 0,
		"Crouching can be blocked by width even with ample headroom.");
	RightBoundary = 1.f;
	Ok &= Expect(Change(Crouch) == Result::Deferred && Probes == 1 && Commits == 0,
		"Retries in the same fixed step cannot advance the stance.");
	Sample.WorldStep = 13;
	Ok &= Expect(Change(Crouch) == Result::Deferred && Probes == 1,
		"A step advanced by a physics probe cannot masquerade as a completed fixed step.");
	Sample.CompletedFixedStep = 13;
	Sample.Ready = false;
	Ok &= Expect(Change(Crouch) == Result::Deferred && Probes == 1, "An active or frozen world cannot run the probe.");
	Sample.Ready = true;
	Sample.Grounded = false;
	Ok &= Expect(Change(Crouch) == Result::Deferred && Probes == 1, "An airborne NPC holds its current stance.");
	Sample.Grounded = true;
	Ok &= Expect(Change(Crouch) == Result::Applied && Live == CharacterShape(Crouch) && Probes == 2 && Commits == 1,
		"A fresh grounded step commits a clear stance exactly once.");
	Ok &= Expect(Change(Crouch) == Result::Applied && Probes == 2 && Commits == 1 &&
		Change(Stand) == Result::Deferred, "Repeating the current stance is idempotent. A second change waits.");
	Sample = {14, 14, 10, true, true};
	Ceiling = FeetY + 1.4f;
	Ok &= Expect(Change(Stand) == Result::Blocked && Live == CharacterShape(Crouch) && Probes == 3 && Commits == 1,
		"A blocked stand leaves the crouching shape in place.");
	Sample = {15, 15, 10, true, true};
	Ceiling = 10.f;
	Ok &= Expect(Change(Stand) == Result::Applied && Live == CharacterShape(Stand) && Probes == 4 && Commits == 2,
		"Standing retries at the same feet plane after the obstruction clears.");

	Sample = {16, 16, 16, true, true};
	Stance = {};
	Ok &= Expect(Change(Crouch) == Result::Deferred && Probes == 4, "A new body needs a fixed step of its own.");
	Sample = {17, 17, 16, true, true};
	for (const Dimensions Invalid : {Dimensions{0.f, 1.f, 1.f}, Dimensions{.8f, .7f, .8f},
		Dimensions{.7f, 1.8f, std::numeric_limits<f32>::infinity()},
		Dimensions{std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max()}})
	{
		Ok &= Expect(Change(Invalid) == Result::InvalidDimensions && Probes == 4 && Commits == 2,
			"Invalid extents fail before collision and leave the body untouched.");
	}
	return Ok;
}

static bool StanceLegs()
{
	using namespace Multiplayer::ArenaNavigation;
	using enum RoutePose;
	const std::vector<RouteStep> Mixed{
		{0, Standing}, {1, Standing, RouteAction::Walk}, {1, Crouching, RouteAction::Crouch},
		{2, Crouching, RouteAction::Walk}, {3, Crouching, RouteAction::Walk}, {3, Standing, RouteAction::Stand},
		{4, Standing, RouteAction::Walk}, {8, Standing, RouteAction::Ladder, 7}
	};
	const xr_span<const RouteStep> Steps = Mixed;
	const auto Crouch = FirstWalkLeg(Steps);
	bool Ok = Expect(Crouch.Nodes == 2 && Crouch.Action == Mixed[2],
		"Walking stops at the crouch node and does not include the duplicate node or the crouch-only edge.");
	const RouteStep AfterCrouch{1, Crouching};
	const RouteStep AfterStand{3, Standing};
	const RouteStep Crawl[]{AfterCrouch, Mixed[3], Mixed[4], Mixed[5]};
	const RouteStep Approach[]{AfterStand, Mixed[6], Mixed[7]};
	const auto Stand = FirstWalkLeg(Crawl);
	const auto Ladder = FirstWalkLeg(Approach);
	Ok &= Expect(Stand.Nodes == 3 && Stand.Action == Mixed[5] && Ladder.Nodes == 2 && Ladder.Action == Mixed[7],
		"Each rebuilt leg begins in its confirmed pose and stops before standing or starting a ladder.");
	const RouteStep AtGoal[]{AfterCrouch, {1, Standing, RouteAction::Stand}};
	const auto FinalStand = FirstWalkLeg(AtGoal);
	const auto FinalCrouch = FirstWalkLeg(xr_span(AtGoal).first(1));
	Ok &= Expect(FinalStand.Nodes == 1 && FinalStand.Action == AtGoal[1] && FinalCrouch.Nodes == 1 && !FinalCrouch.Action,
		"A transition at the destination is still an action. A crouch-only arrival has no extra stand action.");
	return Ok;
}

static bool StanceExecution()
{
	using namespace Multiplayer::ArenaNavigation;
	using enum RoutePose;
	using enum StanceProgress;
	using NPCStance::Result;
	const RouteStep Crouch{11, Crouching, RouteAction::Crouch};
	const RouteStep Stand{14, Standing, RouteAction::Stand};
	StanceTransition Motor;
	RoutePose Physical = Standing;
	u32 Probes = 0;
	Result Response = Result::Deferred;
	const auto Probe = [&](RoutePose Target)
	{
		++Probes;
		if (Response == Result::Applied)
		{
			Physical = Target;
		}
		return Response;
	};
	const auto Observe = [&](u32 Now, u64 Step, bool Grounded = true, bool AtNode = true, bool Settled = true)
	{
		return Motor.Observe(Now, {Step, {}, Grounded}, AtNode, Settled, Probe);
	};

	Motor.Arm(Crouch);
	bool Ok = Expect(Observe(100, 8) == Idle && Probes == 0 && Motor.Action() == Crouch,
		"An armed action cannot resize the body while it is walking.");
	Motor.Arrive(110, 9);
	Ok &= Expect(Observe(111, 9) == Waiting && Observe(120, 10, false) == Waiting &&
		Observe(130, 11, true, true, false) == Waiting && Probes == 0 && Physical == Standing,
		"The motor waits with steering stopped for a new grounded and settled sample.");
	Ok &= Expect(Observe(140, 12) == Waiting && Observe(141, 12) == Waiting && Observe(142, 11) == Waiting &&
		Probes == 1 && Physical == Standing && Motor.Action() == Crouch,
		"A deferred resize keeps the current stance and retries only on a fresh physics step.");
	Response = Result::Applied;
	Ok &= Expect(Observe(150, 13) == Applied && !Motor.Action() && Observe(151, 14) == Idle && Probes == 2 &&
		Physical == Crouching, "A confirmed crouch advances once and becomes the physical starting pose of the next leg.");
	Motor.Arm(Stand);
	Motor.Arrive(160, 15);
	Response = Result::Blocked;
	Ok &= Expect(Observe(170, 16) == Failed && !Motor.Action() && Probes == 3 && Physical == Crouching,
		"A blocked stand ends that attempt and leaves the body crouched.");
	Motor.Arm(Stand);
	Motor.Arrive(180, 17);
	Response = Result::Applied;
	Ok &= Expect(Observe(190, 18) == Applied && Probes == 4 && Physical == Standing,
		"After reaching a safe standing point the body can stand before continuing.");
	Motor.Arm(Crouch);
	Motor.Arrive(200, 19);
	Ok &= Expect(Observe(210, 20, true, false) == LostNode && !Motor.Action() && Probes == 4,
		"Being pushed out of the transition cell requires fresh projection before probing.");
	Motor.Arm(Crouch);
	Motor.Arrive(220, 21);
	Motor.Clear();
	Ok &= Expect(Observe(230, 22) == Idle && Probes == 4 && Physical == Standing,
		"Replacing the route discards a pending resize.");
	Motor.Arm(Crouch);
	Motor.Arrive(240, 23);
	Response = Result::Deferred;
	Ok &= Expect(Observe(1800, 23) == Waiting && Probes == 4,
		"A frozen simulation alone cannot reject a transition.");
	Motor.Arrive(1800, 23);
	Ok &= Expect(Observe(1810, 24) == Failed && !Motor.Action() && Physical == Standing,
		"A genuinely deferred transition times out without changing the body or resetting its original deadline.");
	Motor.Arm(Crouch);
	Motor.Arrive(1820, 25);
	Response = Result::InvalidDimensions;
	Ok &= Expect(Observe(1830, 26) == Failed && Physical == Standing,
		"A configuration rejected by physics cannot advance the route.");
	return Ok;
}

static bool LiveRoutePose()
{
	using namespace Multiplayer::ArenaNavigation;
	using enum RoutePose;
	const NPCStance::Dimensions Stand{.70f, 1.80f, .70f}, Crouch{.80f, 1.20f, .80f};
	const NPCStance::BodyProfile Upright{Stand, Crouch, NPCStance::CharacterShape(Stand)};
	const NPCStance::BodyProfile Bent{Stand, Crouch, NPCStance::CharacterShape(Crouch)};
	const NPCStance::BodyProfile Unknown{Stand, Crouch, {0.4f, 0.6f}};
	const NPCStance::BodyProfile Identical{Stand, Stand, NPCStance::CharacterShape(Stand)};
	const auto Request = MakeStanceRouteRequest(1, 2, false, Upright, Crouching);
	bool Ok = Expect(Request && Request->Start == 1 && Request->Goal == 2 && Request->StartPose == Standing &&
		Request->CanCrouch && Request->GoalPose == Crouching, "Live geometry overrides stale pose and allows a crouch-only goal.");
	const auto Crouched = MakeStanceRouteRequest(2, 1, true, Bent, Standing);
	Ok &= Expect(Crouched && Crouched->StartPose == Crouching && Crouched->GoalPose == Standing,
		"A new order while crouched starts from live geometry and requires standing at a standing-capable goal.");
	const auto Legacy = MakeStanceRouteRequest(1, 2, true, {}, {});
	Ok &= Expect(Legacy && Legacy->StartPose == Standing && Legacy->GoalPose == Standing && !Legacy->CanCrouch &&
		!MakeStanceRouteRequest(1, 2, true, Unknown, {}),
		"Missing legacy pose information permits standing, but a known mismatched body has no valid route.");
	const auto Confirmed = MakeStanceRouteRequest(1, 2, true, Identical, Crouching);
	Ok &= Expect(Confirmed && Confirmed->StartPose == Crouching,
		"Physically identical configurations use the last confirmed logical pose.");
	Recovery Policy;
	Policy.SetRoute(9, 2);
	Policy.Reject(100, Segment::Stance(1, Standing));
	Ok &= Expect(!Policy.CanPlan(599) && Policy.CanPlan(600) && Policy.AvoidsStance(600, 1, Standing) &&
		!Policy.AvoidsStance(600, 1, Crouching) && !Policy.AvoidsStance(600, 2, Standing) &&
		!Policy.AvoidsWalk(600, 1, 2) && !Policy.AvoidsStance(2600, 1, Standing),
		"Recovery temporarily excludes only the failed stationary action.");
	return Ok;
}

static bool BoundResizeAtFixedStep()
{
	using namespace Multiplayer::ArenaNavigation;
	using enum RoutePose;
	using namespace NPCStance;
	const Dimensions Stand{.70f, 1.80f, .70f}, Crouch{.80f, 1.20f, .80f};
	const StanceProfile Baked{{.40f, 1.80f}, {.40f, 1.20f}};
	BodyProfile Body{Stand, Crouch, CharacterShape(Stand)};
	Transition Physics;
	StanceTransition Motor;
	u32 Probes = 0;
	bool Obstructed = false;
	const auto Execute = [&](u32 Now, u64 ActualStep, u64 CompletedStep)
	{
		return Motor.Observe(Now, {ActualStep, {}, true}, true, true, [&](RoutePose Target)
		{
			const auto Dimensions = BoundStanceTarget(Target, Baked, Body);
			if (!Dimensions)
			{
				return NPCStance::Result::InvalidDimensions;
			}
			return Physics.TryChange({ActualStep, CompletedStep, 0, true, true}, *Dimensions, Body.Current,
				[&](const Shape&) { ++Probes; return Obstructed; }, [&](Shape Proposed) { Body.Current = Proposed; });
		});
	};

	Motor.Arm({2, Crouching, RouteAction::Crouch});
	Motor.Arrive(100, 8);
	bool Ok = Expect(Execute(110, 9, 8) == StanceProgress::Waiting && Probes == 0 &&
		Body.Current == CharacterShape(Stand), "An uncompleted world step cannot apply the bound crouch shape.");
	Ok &= Expect(Execute(120, 10, 10) == StanceProgress::Applied && Probes == 1 &&
		Body.Current == CharacterShape(Crouch), "Crouch applies the same configured shape admitted by the planner.");
	Motor.Arm({4, Standing, RouteAction::Stand});
	Motor.Arrive(220, 20);
	Obstructed = true;
	Ok &= Expect(Execute(230, 21, 21) == StanceProgress::Failed && Probes == 2 &&
		Body.Current == CharacterShape(Crouch), "A physical blocker prevents a bound stand while retaining crouch geometry.");
	Body.Standing.Height = 1.9f;
	Ok &= Expect(!BoundStanceTarget(Standing, Baked, Body) && !BoundStanceTarget(Standing, {}, Body),
		"Changing the configured dimensions or losing the bake cannot authorize a stale pending resize.");
	Body.Standing = Stand;
	Obstructed = false;
	Motor.Arm({5, Standing, RouteAction::Stand});
	Motor.Arrive(330, 30);
	Ok &= Expect(Execute(340, 31, 31) == StanceProgress::Applied && Probes == 3 &&
		Body.Current == CharacterShape(Stand), "The unchanged configured stand shape can apply at another node.");
	return Ok;
}

bool Run()
{
	bool Ok = ConfirmedWalking();
	Ok &= BlockedWalking();
	Ok &= Replanning();
	Ok &= BoundedSteering();
	Ok &= NPCStanceGeometry();
	Ok &= NPCStanceTransitions();
	Ok &= StanceLegs();
	Ok &= StanceExecution();
	Ok &= LiveRoutePose();
	Ok &= BoundResizeAtFixedStep();
	if (Ok)
	{
		std::puts("Arena movement checks passed");
	}
	return Ok;
}
}
