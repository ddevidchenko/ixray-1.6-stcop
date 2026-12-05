#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerSteering.h"
#include "../../../xrGame/Multiplayer/WorkerRouteRetry.h"
#include "../../../xrGame/Multiplayer/ArenaMovement.h"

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

bool CheckRouteRetryCadence()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		Driver TickDriver(Start);
		const auto& Authority = TickDriver.Authority();
		WorkerRouteRetry Retry;
		std::chrono::milliseconds Wall{};
		std::vector<u64> Admitted;
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			const u32 FrameTime = static_cast<u32>(Wall.count());
			return TickDriver.Advance(Start + Wall, Paused, NoOp, NoOp, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
				if (const auto Attempt = Retry.TryBegin(Authority, Clock, 1))
				{
					Admitted.push_back(Tick);
					if (Tick == 1 || Tick == 51)
					{
						Retry.RecordFailure(false);
					}
					Valid &= Retry.Publish(Authority, *Attempt, 1, Tick != 1);
				}
				return true;
			}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
		};
		constexpr auto Duration = 1040ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 400ms)
			{
				const auto Before = Admitted.size();
				Valid &= Advance(3000ms, true);
				Valid &= Advance(5000ms, false);
				Valid &= Admitted.size() == Before;
			}
			Valid &= Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return Admitted;
	};
	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(20ms, true);
	const std::vector<u64> Expected{1, 51, 52};
	return Expect("a route failure admits the next retry after one simulation second through catch-up and pauses",
		Valid && Regular == Expected && CatchUp == Expected && Paused == Expected);
}

bool CheckRouteRequestOwnership()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerRouteRetry Retry;
	bool PhaseBound = true;
	bool Replaced = true;
	bool Published = true;
	bool Advanced = true;
	for (u64 Index = 1; Index <= 5; ++Index)
	{
		Advanced &= TickDriver.Advance(Start + std::chrono::milliseconds(Index * 20), false, NoOp, [&](u64) {
			PhaseBound &= !Retry.TryBegin(Authority, PerceptionClock::Worker(5000, &Authority), 1);
			return true;
		}, [&](u64 Tick) {
			const auto Clock = PerceptionClock::Worker(5000, &Authority);
			const u64 Revision = Tick < 3 ? 1 : Tick < 5 ? 2 : 3;
			const auto Attempt = Retry.TryBegin(Authority, Clock, Revision);
			if (Tick == 2)
			{
				Published &= !Attempt;
				return true;
			}
			if (!Attempt)
			{
				Published = false;
				return true;
			}
			PhaseBound &= Retry.Preparing() && !Retry.TryBegin(Authority, Clock, Revision);
			if (Tick == 1)
			{
				Retry.RecordFailure(false);
			}
			if (Tick == 3)
			{
				Retry.RecordFailure(true);
			}
			if (Tick == 4)
			{
				Retry.RecordFailure(false);
				Replaced &= !Retry.Publish(Authority, *Attempt, Revision + 1, true);
			}
			else
			{
				Published &= Retry.Publish(Authority, *Attempt, Revision, false);
			}
			Published &= !Retry.Preparing();
			return true;
		}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
	}
	bool Passed = Expect("worker route admission belongs to Prepare and consumes at most one slot per tick", Advanced && PhaseBound);
	Passed &= Expect("a new route bypasses an old cooldown and a speculative failure does not delay a real build", Published);
	Passed &= Expect("a superseded route cannot publish a result", Replaced);
	return Passed;
}

bool CheckRoutePublicationLifetime()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerRouteRetry Retry;
	std::optional<WorkerRouteAttempt> Previous;
	bool Valid = true;
	const auto Advance = [&](std::chrono::milliseconds Time) {
		return TickDriver.Advance(Start + Time, false, NoOp, [&](u64) {
			if (Previous)
			{
				Valid &= !Retry.Publish(Authority, *Previous, 1, true);
			}
			return true;
		}, [&](u64 Tick) {
			const auto Clock = PerceptionClock::Worker(10000, &Authority);
			const auto Current = Retry.TryBegin(Authority, Clock, 1);
			if (!Current)
			{
				Valid = false;
				return true;
			}
			if (Tick == 1)
			{
				Previous = Current;
			}
			else
			{
				Valid &= Previous && !Retry.Publish(Authority, *Previous, 1, true);
				Valid &= Retry.Preparing() && Retry.Publish(Authority, *Current, 1, true);
			}
			return true;
		}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
	};
	const bool Advanced = Advance(20ms) && Advance(40ms);
	return Expect("a route result belongs to its Prepare attempt and a stale result cannot consume the replacement",
		Valid && Advanced && !Retry.Preparing());
}

bool CheckArenaRetryOwnership()
{
	ArenaMovement::Recovery Policy;
	Policy.Reject(200, ArenaMovement::Segment::Walk(1, 2));
	return Expect("worker route admission can reuse arena exclusions independently of the legacy retry delay",
		!Policy.CanPlan(220) && Policy.CanPlan(220, false) && Policy.AvoidsWalk(220, 1, 2));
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
	Passed &= CheckRouteRetryCadence();
	Passed &= CheckRouteRequestOwnership();
	Passed &= CheckRoutePublicationLifetime();
	Passed &= CheckArenaRetryOwnership();
	Passed &= CheckMotionHandoff();
	Passed &= CheckPreparePhase();
	Passed &= CheckPartitionedFrames();
	return Passed;
}
}

