#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerSteering.h"

#include <array>
#include <cstdio>
#include <limits>
#include <vector>

namespace WorkerStalkerSteeringTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckSolvedRoute()
{
	constexpr std::array Path{
		StalkerSteeringPoint{0.f, 0.f, 0.f},
		StalkerSteeringPoint{1.f, 0.f, 0.f},
		StalkerSteeringPoint{1.f, 0.f, 0.f},
		StalkerSteeringPoint{1.f, 0.f, 2.f}};
	const auto Sample = [&](StalkerSteeringPoint Feet, bool Grounded, u32 LastReached, f32 Speed = 3.f) {
		return FollowStalkerRoute(Feet, Grounded, LastReached, static_cast<u32>(Path.size()), Speed, .3f,
			WorkerFixedTickDriver::PhysicsSubstepSeconds, [&](u32 Index) { return Path[Index]; });
	};

	const auto Approach = Sample({.75f, 0.f, 0.f}, true, 0);
	bool Passed = Expect("steering slows toward a waypoint and cannot advance the route before the solver reaches it",
		Approach.LastReached == 0 && Approach.Velocity == StalkerSteeringPoint{1.5f, 0.f, 0.f});
	const auto Turn = Sample({1.f, 0.f, 0.f}, true, 0);
	Passed &= Expect("the solved arrival consumes coincident waypoints and steers toward the next turn",
		Turn.LastReached == 2 && Turn.Velocity == StalkerSteeringPoint{0.f, 0.f, 3.f});
	Passed &= Expect("airborne samples and another floor cannot confirm arrival",
		Sample({1.f, 0.f, 0.f}, false, 0).LastReached == 0 && Sample({1.f, 2.f, 0.f}, true, 0).LastReached == 0);

	const auto Finished = Sample({1.f, 0.f, 2.f}, true, 2);
	Passed &= Expect("the final solved waypoint releases the motor",
		Finished.LastReached == 3 && Finished.Velocity == StalkerSteeringPoint{});
	Passed &= Expect("stops and invalid paths do not submit motion or advance the cursor",
		Sample({.5f, 0.f, 0.f}, true, 0, 0.f).Velocity == StalkerSteeringPoint{} &&
		Sample({1.f, 0.f, 0.f}, true, 0, 0.f).LastReached == 0 &&
		Sample({}, true, 99).Velocity == StalkerSteeringPoint{} &&
		Sample({std::numeric_limits<f32>::infinity(), 0.f, 0.f}, true, 0).Velocity == StalkerSteeringPoint{});

	bool ReadEmptyRoute = false;
	const auto Empty = FollowStalkerRoute({}, true, 0, 0, 3.f, .3f, .01f, [&](u32) {
		ReadEmptyRoute = true;
		return StalkerSteeringPoint{};
	});
	Passed &= Expect("an empty or rebuilding route holds position without reading a waypoint",
		!ReadEmptyRoute && Empty.LastReached == 0 && Empty.Velocity == StalkerSteeringPoint{});

	const auto Limited = FollowStalkerRoute({}, true, 0, 2, 100.f, .25f, .125f,
		[](u32) { return StalkerSteeringPoint{100.f, 0.f, 0.f}; });
	Passed &= Expect("the motor caps travel to half a foot radius per physics substep",
		Limited.Velocity == StalkerSteeringPoint{1.f, 0.f, 0.f});
	return Passed;
}

bool CheckMotionHandoff()
{
	using enum StalkerSteeringMode;
	WorkerStalkerSteering Steering;
	bool Passed = Expect("interactive bodies can steer and externally controlled bodies keep physics ownership",
		Steering.Plan(true, true, false, false) == StalkerSteeringPlan{Route} &&
		Steering.Plan(true, true, false, true) == StalkerSteeringPlan{PhysicsOnly});
	Passed &= Expect("scripted transforms synchronize the body and bypass the route motor",
		Steering.Plan(true, false, true, false) == StalkerSteeringPlan{Scripted, true});
	Steering.FinishScriptedMotion();
	Passed &= Expect("a missing or noninteractive body keeps the pending handoff",
		Steering.Plan(false, false, false, false) == StalkerSteeringPlan{Unavailable} &&
		Steering.Plan(true, false, false, false) == StalkerSteeringPlan{Unavailable} &&
		!Steering.CanPublishSolved(Route));
	Passed &= Expect("the next solver pass starts from the final scripted transform once",
		Steering.Plan(true, true, false, false) == StalkerSteeringPlan{Route, true} &&
		Steering.CanPublishSolved(Route) &&
		Steering.Plan(true, true, false, false) == StalkerSteeringPlan{Route});
	Steering.FinishScriptedMotion();
	Passed &= Expect("a script that finishes between ticks still hands its pose to the physics controller",
		Steering.Plan(true, true, false, true) == StalkerSteeringPlan{PhysicsOnly, true});
	return Passed;
}

bool CheckPreparePhase()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	WorkerStalkerSteering Steering;
	std::vector<u64> Prepared;
	std::vector<u64> Solved;
	bool Ordered = true;
	const auto Prepare = [&] {
		return Steering.Prepare(TickDriver.Authority(), [&](u64 Tick) { Prepared.push_back(Tick); });
	};
	const auto Advance = [&](Driver::TimePoint At, bool Paused) {
		return TickDriver.Advance(At, Paused, NoOp, [&](u64) {
			Ordered &= !Prepare();
			return true;
		}, [&](u64) {
			Ordered &= Prepare();
			Ordered &= !Prepare();
			return true;
		}, [&](u64 Tick, u32 Substep) {
			Ordered &= !Prepared.empty() && Prepared.back() == Tick;
			if (Substep == PhysicsSubsteps)
			{
				Solved.push_back(Tick);
			}
			return true;
		}, NoOp, NoOp, NoOp, [](u64) {});
	};

	bool Passed = Expect("a frame without a tick and an outside-phase call produce no steering",
		Advance(Start + 19ms, false) && !Prepare() && Prepared.empty());
	Passed &= Expect("catch-up prepares once per tick, before the three owned solver substeps",
		Advance(Start + 60ms, false) && Ordered && Prepared == std::vector<u64>{1, 2, 3} && Prepared == Solved);
	Passed &= Expect("paused time advances neither steering nor physics",
		Advance(Start + 200ms, true) && Prepared.size() == 3 && Solved.size() == 3);
	return Passed;
}

bool CheckPartitionedFrames()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	const auto Simulate = [&](bool CatchUp) {
		Driver TickDriver(Start);
		WorkerStalkerSteering Steering;
		StalkerSteeringPoint Feet{};
		StalkerRouteStep Step{0};
		std::vector<StalkerSteeringPoint> Solved;
		const auto Advance = [&](Driver::TimePoint At) {
			return TickDriver.Advance(At, false, NoOp, NoOp, [&](u64) {
				return Steering.Prepare(TickDriver.Authority(), [&](u64) {
					Step = FollowStalkerRoute(Feet, true, Step.LastReached, 2, 3.f, .3f, Driver::PhysicsSubstepSeconds,
						[](u32 Index) { return StalkerSteeringPoint{static_cast<f32>(Index), 0.f, 0.f}; });
				});
			}, [&](u64, u32) {
				Feet.X += Step.Velocity.X * Driver::PhysicsSubstepSeconds;
				return true;
			}, [&](u64) {
				Solved.push_back(Feet);
				return true;
			}, NoOp, NoOp, [](u64) {});
		};
		if (CatchUp)
		{
			(void)Advance(Start + 80ms);
		}
		else
		{
			for (u32 Tick = 1; Tick <= 4; ++Tick)
			{
				(void)Advance(Start + Tick * 20ms);
			}
		}
		return Solved;
	};
	const auto Uniform = Simulate(false);
	return Expect("equivalent frame partitions publish the same sequence of solved positions",
		Uniform.size() == 4 && Uniform.front().X > 0.f && Uniform == Simulate(true));
}
}

bool Run()
{
	bool Passed = CheckSolvedRoute();
	Passed &= CheckMotionHandoff();
	Passed &= CheckPreparePhase();
	Passed &= CheckPartitionedFrames();
	return Passed;
}
}

