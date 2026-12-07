#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerCreatureSteering.h"
#include "../../../xrGame/Multiplayer/WorkerDynamicObstacleDecisions.h"
#include "../../../xrGame/Multiplayer/WorkerDoorTransitions.h"
#include "../../../xrGame/Multiplayer/ObstacleRefresh.h"
#include "../../../xrPhysics/PHCharacterAvoidanceTiming.h"
#include "../../../xrGame/Multiplayer/WorkerRouteRetry.h"
#include "../../../xrGame/Multiplayer/ArenaMovement.h"

#include <array>
#include <cstdio>
#include <limits>
#include <vector>

namespace WorkerCreatureSteeringTests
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

bool CheckRouteRequestsInsideAttempt()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerRouteRetry Retry;
	std::vector<u64> Admitted;
	bool Valid = true;
	for (u64 Index = 1; Index <= 3; ++Index)
	{
		Valid &= TickDriver.Advance(Start + std::chrono::milliseconds(Index * 20), false, NoOp, NoOp, [&](u64 Tick) {
			// The attack builds a special path inside the attempt, so the request moves to revision 2.
			const u64 Revision = Tick == 3 ? 3 : 2;
			const auto Begun = Retry.TryBegin(Authority, PerceptionClock::Worker(5000, &Authority), Tick == 1 ? 1 : Revision);
			if (!Begun)
			{
				Valid &= !Retry.Adopt(Revision);
				return true;
			}
			Admitted.push_back(Tick);
			const auto Adopted = Retry.Adopt(Revision);
			Valid &= Adopted && Adopted->Tick == Tick && Adopted->Revision == Revision && Retry.ActiveAttempt() == Adopted;
			Retry.RecordFailure(false);
			Valid &= Begun == Adopted || !Retry.Publish(Authority, *Begun, Revision, false);
			Valid &= Adopted && Retry.Publish(Authority, *Adopted, Revision, false) && !Retry.Adopt(Revision);
			return true;
		}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
	}
	return Expect("a request changed inside an attempt belongs to it, including the retry delay after its failure",
		Valid && Admitted == std::vector<u64>{1, 3});
}

bool CheckArenaRetryOwnership()
{
	ArenaMovement::Recovery Policy;
	Policy.Reject(200, ArenaMovement::Segment::Walk(1, 2));
	return Expect("worker route admission can reuse arena exclusions independently of the legacy retry delay",
		!Policy.CanPlan(220) && Policy.CanPlan(220, false) && Policy.AvoidsWalk(220, 1, 2));
}

bool CheckWorkerBlockerLifetimes()
{
	using namespace PHCharacterAvoidance;
	WorkerBlockerClock Clock(WorkerFixedTickDriver::PhysicsSubstepSeconds);
	BlockerTiming Blocker;
	constexpr u16 Object = 37;
	constexpr u32 FrameTime = 100;
	Clock.BeginContacts();
	Blocker.RecordContact(Object, FrameTime, &Clock);
	Clock.EndContacts();
	Clock.CompleteSubstep();
	Blocker.AllowPassage(Object, FrameTime, &Clock);

	bool Passed = Expect("a worker block and its passage grant survive a frame clock jump",
		Blocker.RecentContact(20000, &Clock) == Object && Blocker.AllowsPassage(Object, 20000, &Clock) &&
		!Blocker.AllowsPassage(38, FrameTime, &Clock));

	for (u32 Step = 1; Step <= 180; ++Step)
	{
		Clock.BeginContacts();
		if (Step == 38)
		{
			Passed &= Expect("a worker contact is recent at 37 completed substeps", Blocker.RecentContact(FrameTime, &Clock) == Object);
		}
		if (Step == 180)
		{
			Passed &= Expect("worker passage covers the last collision of its 180-substep window",
				Blocker.AllowsPassage(Object, FrameTime, &Clock));
		}
		Clock.EndContacts();
		Clock.CompleteSubstep();
		if (Step == 38)
		{
			Passed &= Expect("a worker contact expires at 38 completed substeps",
				Blocker.RecentContact(FrameTime, &Clock) == BlockerTiming::InvalidObject);
			Blocker.AllowPassage(Object, FrameTime, &Clock);
		}
	}
	Passed &= Expect("an expired contact cannot refresh passage at the end of 180 substeps",
		!Blocker.AllowsPassage(Object, FrameTime, &Clock));
	return Passed;
}

bool CheckWorkerBlockerProbes()
{
	using namespace PHCharacterAvoidance;
	WorkerBlockerClock Clock(WorkerFixedTickDriver::PhysicsSubstepSeconds);
	BlockerTiming Blocker;
	Blocker.RecordContact(37, 100, &Clock);
	bool Passed = Expect("a probe outside a worker substep cannot create a blocker",
		Blocker.RecentContact(100, &Clock) == BlockerTiming::InvalidObject);
	Clock.BeginContacts();
	Blocker.RecordContact(41, 100, &Clock);
	Clock.EndContacts();
	Passed &= Expect("worker contact is visible when the substep completes",
		Blocker.RecentContact(100, &Clock) == BlockerTiming::InvalidObject);
	Clock.CompleteSubstep();
	Blocker.RecordContact(42, 100, &Clock);
	Blocker.AllowPassage(42, 100, &Clock);
	Passed &= Expect("a probe cannot overwrite a committed worker contact or grant passage",
		Blocker.RecentContact(100, &Clock) == 41 && !Blocker.AllowsPassage(42, 100, &Clock));
	Blocker.AllowPassage(41, 100, &Clock);
	Blocker = {};
	Passed &= Expect("a reset clears both the contact and passage",
		Blocker.RecentContact(100, &Clock) == BlockerTiming::InvalidObject && !Blocker.AllowsPassage(41, 100, &Clock));
	return Passed;
}

bool CheckPartitionedBlockerExpiry()
{
	using namespace PHCharacterAvoidance;
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	struct Expiry
	{
		u64 Contact = 0;
		u64 Passage = 0;
		bool operator==(const Expiry&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		Driver TickDriver(Start);
		WorkerBlockerClock Clock(Driver::PhysicsSubstepSeconds);
		BlockerTiming Blocker;
		constexpr u16 Object = 41;
		u64 Completed = 0;
		Expiry Expired;
		std::chrono::milliseconds Wall{};
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			const u32 FrameTime = static_cast<u32>(Wall.count());
			return TickDriver.Advance(Start + Wall, Paused, NoOp, NoOp, [&](u64 Tick) {
				if (Tick == 2)
				{
					Blocker.AllowPassage(Object, FrameTime, &Clock);
				}
				return true;
			}, [&](u64, u32) {
				if (Completed && !Expired.Contact && Blocker.RecentContact(FrameTime, &Clock) == BlockerTiming::InvalidObject)
				{
					Expired.Contact = Completed;
				}
				if (Completed > 3 && !Expired.Passage && !Blocker.AllowsPassage(Object, FrameTime, &Clock))
				{
					Expired.Passage = Completed;
				}
				Clock.BeginContacts();
				if (Completed == 0)
				{
					Blocker.RecordContact(Object, FrameTime, &Clock);
				}
				Clock.EndContacts();
				Clock.CompleteSubstep();
				++Completed;
				return true;
			}, NoOp, NoOp, NoOp, [](u64) {}).has_value();
		};
		constexpr auto Duration = 1280ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 400ms)
			{
				const u64 Before = Completed;
				Valid &= Advance(3000ms, true);
				Valid &= Advance(5000ms, false);
				Valid &= Completed == Before && Blocker.AllowsPassage(Object, static_cast<u32>(Wall.count()), &Clock);
			}
			Valid &= Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return Expired;
	};
	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(80ms, true);
	return Expect("contacts and passage expire on the same worker substep through catch-up and pauses",
		Valid && Regular == Expiry{39, 183} && CatchUp == Regular && Paused == Regular);
}

bool CheckLegacyBlockerLifetimes()
{
	using namespace PHCharacterAvoidance;
	constexpr u16 Object = 37;
	constexpr u32 Start = u32(-100);
	BlockerTiming Blocker;
	Blocker.RecordContact(Object, Start, nullptr);
	Blocker.AllowPassage(Object, Start + 25, nullptr);
	Blocker.AllowPassage(Object, Start + 250, nullptr);
	return Expect("ordinary worlds keep strict frame-time deadlines through timestamp wrap",
		Blocker.RecentContact(Start + 249, nullptr) == Object &&
		Blocker.RecentContact(Start + 250, nullptr) == BlockerTiming::InvalidObject &&
		Blocker.AllowsPassage(Object, Start + 1224, nullptr) &&
		!Blocker.AllowsPassage(Object, Start + 1225, nullptr));
}

bool CheckWorkerDoorTransitions()
{
	using Driver = WorkerFixedTickDriver;
	using enum WorkerDoorPosition;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	bool Passed = true;
	const auto Run = [&](bool CatchUp) {
		Driver TickDriver(Start);
		const auto& Authority = TickDriver.Authority();
		WorkerDoorTransitions Doors;
		const auto Door = Doors.Register(25);
		if (!Door || !Doors.Watch(*Door, Closed))
		{
			return false;
		}

		std::vector<WorkerDoorPosition> Commands;
		std::vector<u64> Completions;
		std::vector<u64> Ready;
		const auto Advance = [&](std::chrono::milliseconds Wall, bool Paused) {
			u32 Solved = 0;
			const auto Dispatch = [&](const WorkerDoorRequest& Request) {
				Commands.push_back(Request.Target);
				Passed &= Request.Door == Door;
				Passed &= Request.Stalker == (Request.Target == Open ? std::optional<u16>{6} : std::nullopt);
				Passed &= Doors.Watch(*Door, Request.Target).has_value();
				return true;
			};
			const auto Poll = [&](const WorkerDoorMotion& Motion) {
				Passed &= Expect("door completion reads only after all physics substeps",
					Solved == PhysicsSubsteps);
				const auto Tick = Authority.ActiveTickPhase()->Tick;
				return Motion.Target == Open ? Tick >= 4 : true;
			};
			return TickDriver.Advance(Start + Wall, Paused, NoOp, [&](u64) {
				Passed &= Expect("requests and dispatch belong to Prepare",
					!Doors.Request(Authority, *Door, Open, 6) && !Doors.Dispatch(Authority, Dispatch));
				return true;
			}, [&](u64 Tick) {
				Solved = 0;
				Passed &= Expect("completion cannot publish in Prepare", !Doors.AfterPhysics(Authority, Poll, [](auto) {}));
				if (Tick >= 2 && Tick <= 6)
				{
					if (Doors.Request(Authority, *Door, Open, Tick == 6 ? 7 : 6))
					{
						Ready.push_back(Tick);
					}
					if (Tick < 6)
					{
						Passed &= Expect("two stalkers can request the same pose",
							Doors.Request(Authority, *Door, Open, 7) == (Tick == 5));
					}
					Passed &= Expect("an opposing request waits even when the door was closed",
						!Doors.Request(Authority, *Door, Closed, 8) && Doors.Blocks(*Door, Closed));
				}
				Passed &= Expect("a door request is dispatched once per Prepare",
					Doors.Dispatch(Authority, Dispatch) && !Doors.Dispatch(Authority, Dispatch));
				return true;
			}, [&](u64, u32) {
				++Solved;
				return true;
			}, [&](u64 Tick) {
				Passed &= Expect("one completion pass runs per PoseHistory",
					Doors.AfterPhysics(Authority, Poll, [&](const auto&) { Completions.push_back(Tick); }) &&
					!Doors.AfterPhysics(Authority, Poll, [](auto) {}));
				return true;
			}, NoOp, NoOp, [](u64) {}).has_value();
		};

		if (CatchUp)
		{
			Passed &= Advance(40ms, false);
			Passed &= Advance(1040ms, true);
			Passed &= Advance(2040ms, false);
			Passed &= Expect("paused time does not complete an opening door", Completions == std::vector<u64>{1});
			Passed &= Advance(2120ms, false);
			Passed &= Advance(2160ms, false);
		}
		else
		{
			for (u64 Tick = 1; Tick <= 8; ++Tick)
			{
				Passed &= Advance(std::chrono::milliseconds(Tick * 20), false);
			}
		}

		bool Valid = Expect("routes may pass starting with the Prepare after the solved open limit", Ready == std::vector<u64>{5, 6});
		Valid &= Expect("the last stalker to leave releases the door once", Commands == std::vector{Open, Closed});
		Valid &= Expect("the opening is confirmed once and the restored pose has its own completion",
			Completions == std::vector<u64>{1, 4, 7});
		return Valid;
	};

	Passed &= Run(false);
	Passed &= Run(true);
	return Passed;
}

bool CheckWorkerDoorCallbackLifetime()
{
	using Driver = WorkerFixedTickDriver;
	using enum WorkerDoorPosition;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerDoorTransitions Doors;
	const auto OldDoor = Doors.Register(30);
	if (!OldDoor)
	{
		return false;
	}

	bool Passed = Expect("a live door ID cannot be registered twice", !Doors.Register(30));
	auto Replaced = Doors.Watch(*OldDoor, Open);
	auto Reversed = Doors.Watch(*OldDoor, Closed);
	Passed &= Expect("reversing a door supersedes the earlier callback",
		Replaced && Reversed && !Doors.Watching(*Replaced) && Doors.Watching(*Reversed));

	std::optional<WorkerDoorMotion> Replacement;
	std::vector<WorkerDoorMotion> Confirmed;
	const auto Advance = [&](std::chrono::milliseconds Wall) {
		return TickDriver.Advance(Start + Wall, false, NoOp, NoOp, NoOp, [](u64, u32) { return true; }, [&](u64 Tick) {
			return Doors.AfterPhysics(Authority, [&](const WorkerDoorMotion& Motion) {
				if (Tick == 1)
				{
					Passed &= Expect("only the current reversal is queried", Motion == Reversed);
					Doors.Retire(*OldDoor);
					const auto NewDoor = Doors.Register(OldDoor->Id);
					Passed &= Expect("reusing a door ID creates a fresh lifetime", NewDoor && NewDoor != OldDoor);
					if (NewDoor)
					{
						Replacement = Doors.Watch(*NewDoor, Open);
					}
				}
				else
				{
					Passed &= Expect("replacement is queried on the next solved tick", Motion == Replacement);
				}
				return true;
			}, [&](const auto& Motion) { Confirmed.push_back(Motion); });
		}, NoOp, NoOp, [](u64) {}).has_value();
	};
	Passed &= Advance(20ms);
	Passed &= Expect("retirement during a callback discards that completion", Confirmed.empty());
	Passed &= Advance(40ms);
	Passed &= Expect("only the replacement lifetime publishes", Replacement && Confirmed == std::vector{*Replacement});
	return Passed;
}

bool CheckWorkerDoorLockedAndDeclined()
{
	using Driver = WorkerFixedTickDriver;
	using enum WorkerDoorPosition;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerDoorTransitions Doors;
	const auto Door = Doors.Register(14);
	if (!Door || !Doors.Watch(*Door, Closed))
	{
		return false;
	}

	bool Passed = true;
	std::vector<u64> Uses;
	for (u64 Index = 1; Index <= 7; ++Index)
	{
		Passed &= TickDriver.Advance(Start + std::chrono::milliseconds(Index * 20), false, NoOp, NoOp, [&](u64 Tick) {
			if (Tick != 1 && Tick != 5)
			{
				Doors.SetLocked(*Door, Tick == 2);
				Passed &= Expect("a lock or a declined script action leaves the route waiting",
					Doors.Request(Authority, *Door, Open, 1) == (Tick == 7));
			}
			return Doors.Dispatch(Authority, [&](const WorkerDoorRequest& Request) {
				Uses.push_back(Tick);
				Passed &= Request.Target == Open;
				if (Tick == 6)
				{
					Passed &= Doors.Watch(*Door, Open).has_value();
				}
				return true;
			});
		}, [](u64, u32) { return true; }, [&](u64) {
			return Doors.AfterPhysics(Authority, [](auto) { return true; }, [](auto) {});
		}, NoOp, NoOp, [](u64) {}).has_value();
	}

	Passed &= Expect("an ignored use does not toggle each tick and a new claim can try again", Uses == std::vector<u64>{3, 6});
	return Passed;
}

bool CheckWorkerDoorDispatchRetry()
{
	using Driver = WorkerFixedTickDriver;
	using enum WorkerDoorPosition;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerDoorTransitions Doors;
	const auto Door = Doors.Register(14);
	if (!Door || !Doors.Watch(*Door, Closed))
	{
		return false;
	}
	bool Passed = true;
	std::vector<u16> Uses;
	for (u64 Index = 1; Index <= 4; ++Index)
	{
		Passed &= TickDriver.Advance(Start + std::chrono::milliseconds(Index * 20), false, NoOp, NoOp, [&](u64 Tick) {
			if (Tick > 1)
			{
				const u16 Stalker = Tick == 2 ? 6 : 7;
				Passed &= Expect("a request that reaches the door admits the surviving stalker on the next tick",
					Doors.Request(Authority, *Door, Open, Stalker) == (Tick == 4));
			}
			return Doors.Dispatch(Authority, [&](const WorkerDoorRequest& Request) {
				Uses.push_back(Request.Stalker.value_or(0));
				if (Request.Stalker == 6)
				{
					return false;
				}
				Passed &= Doors.Watch(*Door, Open).has_value();
				return true;
			});
		}, [](u64, u32) { return true; }, [&](u64) {
			return Doors.AfterPhysics(Authority, [](auto) { return true; }, [](auto) {});
		}, NoOp, NoOp, [](u64) {}).has_value();
	}
	Passed &= Expect("an undelivered request does not suppress the next stalker's dispatch", Uses == std::vector<u16>{6, 7});
	return Passed;
}

bool CheckWorkerDynamicObstacleDecisions()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerDynamicObstacleDecisions Decisions;
	constexpr WorkerCombatant First{10, 1};
	constexpr WorkerCombatant Second{11, 2};
	constexpr WorkerCombatant Third{12, 3};
	constexpr WorkerCombatant Fourth{13, 4};
	constexpr WorkerCombatant NoRoute{14, 5};
	constexpr std::array Roster{First, Second, Third, Fourth, NoRoute};
	constexpr auto NoOp = [](u64) { return true; };
	bool Passed = true;
	int Gathered = 0;
	int Followed = 0;

	const auto Advance = [&](std::chrono::milliseconds Wall, bool Paused) {
		return TickDriver.Advance(Start + Wall, Paused, NoOp, [&](u64) {
			const auto UnexpectedStage = [&](WorkerCombatant) {
				Passed &= Expect("Decisions cannot stage a route", false);
				return false;
			};
			Passed &= Expect("the collision owner rejects phases other than Prepare",
				!Decisions.Run(Authority, Roster, UnexpectedStage, [](auto) {}, [](auto) {}));
			return true;
		}, [&](u64 Tick) {
			std::vector<WorkerCombatant> Staged;
			const auto Stage = [&](WorkerCombatant Life) {
				Staged.push_back(Life);
				return Life != NoRoute;
			};
			const auto Gather = [&](const auto& Report) {
				++Gathered;
				Passed &= Expect("every route is staged before collision decisions are made", std::ranges::equal(Staged, Roster));
				Passed &= Expect("route readers cannot see partial or prior-tick results", !Decisions.Find(Authority, First));
				Passed &= Expect("the first collision group can publish a yield", Report(Second, First));
				(void)Report(Second, First);
				Passed &= Expect("conflicts cannot use a retired life", !Report(Fourth, {First.Id, 99}));
				Passed &= Expect("a route cannot yield to itself", !Report(First, First));
				Passed &= Expect("a route that was not staged has no collision decision", !Report(NoRoute, First));
				if (Tick == 1)
				{
					Passed &= Expect("a second independent group can publish in the same tick", Report(Fourth, Third));
				}
			};
			const auto Follow = [&](WorkerCombatant Life) {
				++Followed;
				const auto* Result = Decisions.Find(Authority, Life);
				if (Life == First)
				{
					Passed &= Expect("the passing route sees the candidate from its own collision group",
						Result && !Result->Wait && Result->Candidates == std::vector{Second});
					const auto* Again = Decisions.Find(Authority, First);
					Passed &= Expect("repeated reads keep the same candidates", Again && Again->Candidates == std::vector{Second});
					Passed &= Expect("result reads require the exact registry birth", !Decisions.Find(Authority, {First.Id, 99}));
				}
				else if (Life == NoRoute)
				{
					Passed &= Expect("an ineligible route gets no result", !Result);
				}
				else
				{
					const bool Wait = Life == Second || (Life == Fourth && Tick == 1);
					const auto Candidates = Life == Third && Tick == 1 ? std::vector{Fourth} : std::vector<WorkerCombatant>{};
					Passed &= Expect("each route sees only the current tick's decision and candidates",
						Result && Result->Wait == Wait && Result->Candidates == Candidates);
				}
			};
			Passed &= Expect("Prepare runs exactly once in the tick", Decisions.Run(Authority, Roster, Stage, Gather, Follow));
			const auto UnexpectedStage = [](WorkerCombatant) { return false; };
			Passed &= Expect("a duplicate call does not republish or follow routes",
				!Decisions.Run(Authority, Roster, UnexpectedStage, Gather, Follow));
			return true;
		}, [](u64, u32) { return true; }, [&](u64) {
			Passed &= Expect("route results are only visible during Prepare", !Decisions.Find(Authority, First));
			return true;
		}, NoOp, NoOp, [](u64) {}).has_value();
	};

	Passed &= Expect("a frame can prepare two distinct fixed ticks", Advance(40ms, false) && Gathered == 2 && Followed == 10);
	Passed &= Expect("paused time does not publish new decisions", Advance(3040ms, true) && Gathered == 2 && Followed == 10);
	return Passed;
}

bool CheckWorkerDynamicConflictOrder()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerDynamicObstacleDecisions Decisions;
	constexpr WorkerCombatant A{1, 1};
	constexpr WorkerCombatant B{2, 1};
	constexpr WorkerCombatant C{3, 1};
	constexpr WorkerCombatant D{4, 1};
	constexpr std::array Roster{C, D, B, A};
	constexpr auto NoOp = [](u64) { return true; };
	bool Passed = true;
	const auto Update = TickDriver.Advance(Start + 20ms, false, NoOp, NoOp, [&](u64) {
		return Decisions.Run(Authority, Roster, [](WorkerCombatant) { return true; },
			[&](const auto& Report) {
				Passed &= Report(D, A);
				Passed &= Report(B, C);
				Passed &= Report(B, A);
				(void)Report(A, D);
			},
			[&](WorkerCombatant) {
				const auto* First = Decisions.Find(Authority, A);
				const auto* Second = Decisions.Find(Authority, B);
				const auto* Third = Decisions.Find(Authority, C);
				const auto* Fourth = Decisions.Find(Authority, D);
				Passed &= Expect("passing routes publish unique candidates in ID order",
					First && !First->Wait && First->Candidates == std::vector{B, D});
				Passed &= Expect("conflicting lower-priority routes wait",
					Second && Second->Wait && Fourth && Fourth->Wait);
				Passed &= Expect("a route that only conflicts with a waiting route can also pass",
					Third && !Third->Wait && Third->Candidates == std::vector{B});
			});
	}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {});
	return Passed && Update.has_value();
}

bool CheckWorkerDynamicObstacleRefresh()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	constexpr WorkerCombatant Priority{1, 1};
	constexpr WorkerCombatant Delayed{2, 1};
	constexpr WorkerCombatant Partner{3, 1};
	constexpr WorkerCombatant Regular{4, 1};
	constexpr WorkerCombatant RegularPartner{5, 1};
	constexpr std::array Roster{Priority, Delayed, Partner, Regular, RegularPartner};
	bool Valid = true;
	bool OneWideScan = true;

	const auto Simulate = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		Driver TickDriver(Start);
		const auto& Authority = TickDriver.Authority();
		WorkerDynamicObstacleDecisions Decisions;
		WorkerObstacleRefresh DelayedRefresh;
		WorkerObstacleRefresh RegularRefresh;
		WorkerObstacleRefresh StaticRefresh;
		std::vector<u64> DelayedWide;
		std::vector<u64> RegularWide;
		std::vector<u64> StaticWide;
		std::chrono::milliseconds Wall{};

		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			const u32 FrameTime = static_cast<u32>(5000 + Wall.count());
			return TickDriver.Advance(Start + Wall, Paused, NoOp, NoOp, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
				return Decisions.Run(Authority, Roster,
					[&](WorkerCombatant Life) { return Life != Delayed || Tick != 53; },
					[&](const auto& Report) {
						(void)Report(Regular, RegularPartner);
						if (Tick == 50 || Tick == 51)
						{
							(void)Report(Priority, Delayed);
						}
						else if (Tick < 50 || Tick > 53)
						{
							(void)Report(Delayed, Partner);
						}
					},
					[&](WorkerCombatant Life) {
						if (Life != Delayed && Life != Regular)
						{
							return;
						}
						const auto* Decision = Decisions.Find(Authority, Life);
						const bool HasCandidates = Decision && !Decision->Wait && !Decision->Candidates.empty();
						auto& Refresh = Life == Delayed ? DelayedRefresh : RegularRefresh;
						const auto Radius = Refresh.TryCandidateRadius(Clock, HasCandidates);

						if (Life == Delayed && Tick >= 50 && Tick <= 53)
						{
							Valid &= !Radius;
						}
						else
						{
							Valid &= Radius == 2.f || Radius == 100.f;
						}
						if (Radius == 100.f)
						{
							auto& WideScans = Life == Delayed ? DelayedWide : RegularWide;
							WideScans.push_back(Tick);
							OneWideScan &= Refresh.TryCandidateRadius(Clock, HasCandidates) == 2.f;
						}
						if (Life == Delayed && Decision && !Decision->Wait && StaticRefresh.Radius(Clock) == 100.f)
						{
							StaticWide.push_back(Tick);
						}
					});
			}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
		};

		constexpr auto Duration = 2160ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 800ms)
			{
				Valid &= Advance(3000ms, true);
				Valid &= Advance(5000ms, false);
				Valid &= TickDriver.CompletedTick() == 40;
			}
			Valid &= Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		bool Passed = Expect("the first scan after a wait, empty decision and absent route sets the next wide deadline",
			DelayedWide == std::vector<u64>{54, 104});
		Passed &= Expect("continuous dynamic candidates widen every simulation second",
			RegularWide == std::vector<u64>{50, 100});
		Passed &= Expect("static and dynamic queries for one stalker own independent deadlines",
			StaticWide == std::vector<u64>{52, 102});
		return Passed;
	};

	bool Passed = Simulate(20ms, false);
	Passed &= Simulate(80ms, false);
	Passed &= Simulate(80ms, true);
	Passed &= Expect("a wide scan spends the interval once", OneWideScan);
	return Passed && Valid;
}

bool CheckWorkerStaticObstacleRefresh()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds FrameSize, bool Pause) {
		Driver TickDriver(Start);
		const auto& Authority = TickDriver.Authority();
		WorkerObstacleRefresh Refresh;
		std::chrono::milliseconds Wall{};
		std::vector<u64> WideScans;
		const auto Advance = [&](std::chrono::milliseconds Delta, bool Paused) {
			Wall += Delta;
			const u32 FrameTime = static_cast<u32>(5000 + Wall.count());
			return TickDriver.Advance(Start + Wall, Paused, NoOp, NoOp, [&](u64 Tick) {
				const auto Clock = PerceptionClock::Worker(FrameTime, &Authority);
				const float Radius = Refresh.Radius(Clock);
				Valid &= Radius == 2.f || Radius == 100.f;
				if (Radius == 100.f)
				{
					WideScans.push_back(Tick);
				}
				return true;
			}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
		};
		constexpr auto Duration = 2080ms;
		for (auto Elapsed = 0ms; Elapsed < Duration; Elapsed += FrameSize)
		{
			if (Pause && Elapsed == 800ms)
			{
				Valid &= Advance(3000ms, true);
				Valid &= Advance(5000ms, false);
				Valid &= TickDriver.CompletedTick() == 40 && WideScans.empty();
			}
			Valid &= Advance(std::min(FrameSize, Duration - Elapsed), false);
		}
		return WideScans;
	};
	const auto Regular = Sample(20ms, false);
	const auto CatchUp = Sample(80ms, false);
	const auto Paused = Sample(80ms, true);
	return Expect("worker static obstacle scans widen once per simulation second through catch-up and pauses",
		Valid && Regular == std::vector<u64>{50, 100} && CatchUp == Regular && Paused == Regular);
}

bool CheckLateWorkerObstacleRefresh()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerObstacleRefresh Refresh;
	WorkerObstacleRefresh OtherStalker;
	bool Valid = true;
	bool OneWideScan = true;
	bool FreshStalker = true;
	std::vector<u64> WideScans;
	for (u64 Index = 1; Index <= 126; ++Index)
	{
		Valid &= TickDriver.Advance(Start + std::chrono::milliseconds(Index * 20), false, NoOp, NoOp, [&](u64 Tick) {
			const auto Clock = PerceptionClock::Worker(5000, &Authority);
			if (Tick < 75)
			{
				return true;
			}
			if (Tick == 126)
			{
				Refresh = {};
			}
			if (Refresh.Radius(Clock) == 100.f)
			{
				WideScans.push_back(Tick);
				OneWideScan &= Refresh.Radius(Clock) == 2.f;
			}
			if (Tick == 75)
			{
				FreshStalker = OtherStalker.Radius(Clock) == 100.f;
			}
			return true;
		}, [](u64, u32) { return true; }, NoOp, NoOp, NoOp, [](u64) {}).has_value();
	}

	bool Passed = Expect("a late route widens once and starts its next interval from the scan it actually runs",
		Valid && OneWideScan && WideScans == std::vector<u64>{75, 125, 126});
	Passed &= Expect("each worker stalker owns its own wide refresh cadence", FreshStalker);
	return Passed;
}

bool CheckFrameObstacleRefreshRadius()
{
	return Expect("frame obstacle refresh keeps the legacy radius boundary",
		FrameObstacleRefreshRadius(1001) == 2.f && FrameObstacleRefreshRadius(1002) == 100.f &&
		FrameObstacleRefreshRadius(20000) == 100.f);
}

bool CheckSolvedRoute()
{
	constexpr std::array Path{
		CreatureSteeringPoint{0.f, 0.f, 0.f},
		CreatureSteeringPoint{1.f, 0.f, 0.f},
		CreatureSteeringPoint{1.f, 0.f, 0.f},
		CreatureSteeringPoint{1.f, 0.f, 2.f}};
	const auto Sample = [&](CreatureSteeringPoint Feet, bool Grounded, u32 LastReached, f32 Speed = 3.f) {
		return FollowCreatureRoute(Feet, Grounded, LastReached, static_cast<u32>(Path.size()), Speed, .3f,
			WorkerFixedTickDriver::PhysicsSubstepSeconds, [&](u32 Index) { return Path[Index]; });
	};

	const auto Approach = Sample({.75f, 0.f, 0.f}, true, 0);
	bool Passed = Expect("steering slows toward a waypoint and cannot advance the route before the solver reaches it",
		Approach.LastReached == 0 && Approach.Velocity == CreatureSteeringPoint{1.5f, 0.f, 0.f});
	const auto Turn = Sample({1.f, 0.f, 0.f}, true, 0);
	Passed &= Expect("the solved arrival consumes coincident waypoints and steers toward the next turn",
		Turn.LastReached == 2 && Turn.Velocity == CreatureSteeringPoint{0.f, 0.f, 3.f});
	Passed &= Expect("airborne samples and another floor cannot confirm arrival",
		Sample({1.f, 0.f, 0.f}, false, 0).LastReached == 0 && Sample({1.f, 2.f, 0.f}, true, 0).LastReached == 0);

	const auto Finished = Sample({1.f, 0.f, 2.f}, true, 2);
	Passed &= Expect("the final solved waypoint releases the motor",
		Finished.LastReached == 3 && Finished.Velocity == CreatureSteeringPoint{});
	Passed &= Expect("stops and invalid paths do not submit motion or advance the cursor",
		Sample({.5f, 0.f, 0.f}, true, 0, 0.f).Velocity == CreatureSteeringPoint{} &&
		Sample({1.f, 0.f, 0.f}, true, 0, 0.f).LastReached == 0 &&
		Sample({}, true, 99).Velocity == CreatureSteeringPoint{} &&
		Sample({std::numeric_limits<f32>::infinity(), 0.f, 0.f}, true, 0).Velocity == CreatureSteeringPoint{});

	bool ReadEmptyRoute = false;
	const auto Empty = FollowCreatureRoute({}, true, 0, 0, 3.f, .3f, .01f, [&](u32) {
		ReadEmptyRoute = true;
		return CreatureSteeringPoint{};
	});
	Passed &= Expect("an empty or rebuilding route holds position without reading a waypoint",
		!ReadEmptyRoute && Empty.LastReached == 0 && Empty.Velocity == CreatureSteeringPoint{});

	const auto Limited = FollowCreatureRoute({}, true, 0, 2, 100.f, .25f, .125f,
		[](u32) { return CreatureSteeringPoint{100.f, 0.f, 0.f}; });
	Passed &= Expect("the motor caps travel to half a foot radius per physics substep",
		Limited.Velocity == CreatureSteeringPoint{1.f, 0.f, 0.f});
	return Passed;
}

bool CheckMotionHandoff()
{
	using enum CreatureSteeringMode;
	WorkerCreatureSteering Steering;
	bool Passed = Expect("interactive bodies can steer and externally controlled bodies keep physics ownership",
		Steering.Plan(true, true, false, false, false) == CreatureSteeringPlan{Route} &&
		Steering.Plan(true, true, false, true, false) == CreatureSteeringPlan{PhysicsOnly, false, true});
	Passed &= Expect("a body that physics alone moves, such as a jumping monster, has no AI control on any such tick",
		Steering.Plan(true, true, false, true, false).ReleaseControl && Steering.Plan(true, true, false, true, false).ReleaseControl &&
		!Steering.Plan(true, true, false, false, false).ReleaseControl);
	Passed &= Expect("scripted transforms synchronize the body and bypass the route motor",
		Steering.Plan(true, false, true, false, false) == CreatureSteeringPlan{Scripted, true});
	Steering.FinishScriptedMotion();
	Passed &= Expect("a missing or noninteractive body keeps the pending handoff",
		Steering.Plan(false, false, false, false, false) == CreatureSteeringPlan{Unavailable} &&
		Steering.Plan(true, false, false, false, false) == CreatureSteeringPlan{Unavailable} &&
		!Steering.CanPublishSolved(Route));
	Passed &= Expect("the next solver pass starts from the final scripted transform once",
		Steering.Plan(true, true, false, false, false) == CreatureSteeringPlan{Route, true} &&
		Steering.CanPublishSolved(Route) &&
		Steering.Plan(true, true, false, false, false) == CreatureSteeringPlan{Route});
	Steering.FinishScriptedMotion();
	Passed &= Expect("a script that finishes between ticks still hands its pose to the physics controller",
		Steering.Plan(true, true, false, true, false) == CreatureSteeringPlan{PhysicsOnly, true, true});
	return Passed;
}

bool CheckFlight()
{
	using enum CreatureSteeringMode;
	bool Passed = Expect("a creature without a body that flies glides along its route",
		SelectCreatureSteeringMode(false, false, false, false, true) == Flight);
	Passed &= Expect("a body takes over from flight once it exists",
		SelectCreatureSteeringMode(true, true, false, false, true) == Route &&
		SelectCreatureSteeringMode(true, true, false, true, true) == PhysicsOnly &&
		SelectCreatureSteeringMode(true, false, true, false, true) == Scripted);
	Passed &= Expect("a creature without a body that does not fly cannot steer",
		SelectCreatureSteeringMode(false, false, false, false, false) == Unavailable);

	WorkerCreatureSteering Steering;
	Passed &= Expect("flight neither synchronizes a body nor releases AI control, and publishes its glide",
		Steering.Plan(false, false, false, false, true) == CreatureSteeringPlan{Flight} && Steering.CanPublishSolved(Flight));
	Steering.FinishScriptedMotion();
	Passed &= Expect("flight keeps a scripted handoff for the body that comes back",
		Steering.Plan(false, false, false, false, true) == CreatureSteeringPlan{Flight} && Steering.CanPublishSolved(Flight) &&
		Steering.Plan(true, true, false, false, false) == CreatureSteeringPlan{Route, true});
	return Passed;
}

bool CheckPreparePhase()
{
	using Driver = WorkerFixedTickDriver;
	constexpr Driver::TimePoint Start{};
	constexpr auto NoOp = [](u64) { return true; };
	Driver TickDriver(Start);
	WorkerCreatureSteering Steering;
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
		WorkerCreatureSteering Steering;
		CreatureSteeringPoint Feet{};
		CreatureRouteStep Step{0};
		std::vector<CreatureSteeringPoint> Solved;
		const auto Advance = [&](Driver::TimePoint At) {
			return TickDriver.Advance(At, false, NoOp, NoOp, [&](u64) {
				return Steering.Prepare(TickDriver.Authority(), [&](u64) {
					Step = FollowCreatureRoute(Feet, true, Step.LastReached, 2, 3.f, .3f, Driver::PhysicsSubstepSeconds,
						[](u32 Index) { return CreatureSteeringPoint{static_cast<f32>(Index), 0.f, 0.f}; });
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
	Passed &= CheckWorkerDoorTransitions();
	Passed &= CheckWorkerDoorCallbackLifetime();
	Passed &= CheckWorkerDoorLockedAndDeclined();
	Passed &= CheckWorkerDoorDispatchRetry();
	Passed &= CheckWorkerDynamicObstacleDecisions();
	Passed &= CheckWorkerDynamicConflictOrder();
	Passed &= CheckWorkerDynamicObstacleRefresh();
	Passed &= CheckWorkerStaticObstacleRefresh();
	Passed &= CheckLateWorkerObstacleRefresh();
	Passed &= CheckFrameObstacleRefreshRadius();
	Passed &= CheckWorkerBlockerLifetimes();
	Passed &= CheckWorkerBlockerProbes();
	Passed &= CheckPartitionedBlockerExpiry();
	Passed &= CheckLegacyBlockerLifetimes();
	Passed &= CheckRouteRetryCadence();
	Passed &= CheckRouteRequestOwnership();
	Passed &= CheckRoutePublicationLifetime();
	Passed &= CheckRouteRequestsInsideAttempt();
	Passed &= CheckArenaRetryOwnership();
	Passed &= CheckMotionHandoff();
	Passed &= CheckFlight();
	Passed &= CheckPreparePhase();
	Passed &= CheckPartitionedFrames();
	return Passed;
}
}

