#include "../../../xrGame/Multiplayer/WorkerCombatScores.h"
#include "../../../xrGame/Multiplayer/WorkerMonsterTicks.h"

#include <cstdio>
#include <vector>

namespace WorkerMonsterTicksTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;
using Driver = WorkerFixedTickDriver;
constexpr Driver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

struct Visit
{
	u64 Tick;
	u16 Id;
	bool Pose;

	bool operator==(const Visit&) const = default;
};

bool CheckTickPass()
{
	Driver TickDriver(Start);
	WorkerMonsterTicks Ticks;
	std::vector<WorkerCombatant> Roster;
	std::vector<Visit> Visits;
	bool Correct = true;
	const auto Collect = [&](u64 Tick) {
		return [&, Tick](auto& Lives) {
			// Collected out of order. The second tick adds a monster and the third retires one.
			Lives.push_back({9, 3});
			if (Tick < 3)
			{
				Lives.push_back({4, 2});
			}
			if (Tick >= 2)
			{
				Lives.push_back({6, 5});
			}
			Lives.push_back({2, 1});
		};
	};
	const auto Control = [&](u64 Tick) {
		return [&, Tick](WorkerCombatant Life) { Visits.push_back({Tick, Life.Id, false}); };
	};
	const auto Pose = [&](u64 Tick) {
		return [&, Tick](WorkerCombatant Life) { Visits.push_back({Tick, Life.Id, true}); };
	};

	for (u64 Frame = 1; Frame <= 3; ++Frame)
	{
		Correct &= TickDriver.Advance(Start + std::chrono::milliseconds(Frame * 20), false, NoOp, [&](u64 Tick) {
			Correct &= !Ticks.Prepare(TickDriver.Authority(), Roster, Collect(Tick), Control(Tick));
			return true;
		}, [&](u64 Tick) {
			Correct &= !Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose(Tick));
			Correct &= Ticks.Prepare(TickDriver.Authority(), Roster, Collect(Tick), Control(Tick));
			Correct &= !Ticks.Prepare(TickDriver.Authority(), Roster, Collect(Tick), Control(Tick));
			return true;
		}, [&](u64 Tick, u32) {
			Correct &= !Ticks.Prepare(TickDriver.Authority(), Roster, Collect(Tick), Control(Tick));
			Correct &= !Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose(Tick));
			return true;
		}, [&](u64 Tick) {
			Correct &= !Ticks.Publish(TickDriver.Authority(), Tick + 1, Roster, Pose(Tick));
			Correct &= Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose(Tick));
			Correct &= !Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose(Tick));
			return true;
		}, [&](u64 Tick) {
			Correct &= !Ticks.Prepare(TickDriver.Authority(), Roster, Collect(Tick), Control(Tick));
			return true;
		}, NoOp, [](u64) {}).has_value();
	}

	const std::vector<Visit> Expected{
		{1, 2, false}, {1, 4, false}, {1, 9, false}, {1, 2, true}, {1, 4, true}, {1, 9, true},
		{2, 2, false}, {2, 4, false}, {2, 6, false}, {2, 9, false}, {2, 2, true}, {2, 4, true}, {2, 6, true}, {2, 9, true},
		{3, 2, false}, {3, 6, false}, {3, 9, false}, {3, 2, true}, {3, 6, true}, {3, 9, true}};
	return Expect("each tick steers the current roster in Prepare and publishes the same roster in PoseHistory, in ID order",
		Correct && Visits == Expected && TickDriver.CompletedTick() == 3);
}

bool CheckPoseNeedsPreparedTick()
{
	Driver TickDriver(Start);
	WorkerMonsterTicks Ticks;
	std::vector<WorkerCombatant> Roster;
	u32 Poses = 0;
	bool Correct = true;
	const auto Pose = [&](WorkerCombatant) { ++Poses; };
	const auto Collect = [](auto& Lives) { Lives.push_back({3, 1}); };

	// The pass starts after Prepare of the first tick, so that tick has no steered roster to publish.
	Correct &= TickDriver.Advance(Start + 20ms, false, NoOp, NoOp, NoOp, [](u64, u32) { return true; }, [&](u64 Tick) {
		Correct &= !Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose);
		return true;
	}, NoOp, NoOp, [](u64) {}).has_value();

	// The second tick prepares. The third skips Prepare and must not reuse the second roster.
	for (const auto Time : {40ms, 60ms})
	{
		Correct &= TickDriver.Advance(Start + Time, false, NoOp, NoOp, [&](u64 Tick) {
			if (Tick == 2)
			{
				Correct &= Ticks.Prepare(TickDriver.Authority(), Roster, Collect, [](WorkerCombatant) {});
			}
			return true;
		}, [](u64, u32) { return true; }, [&](u64 Tick) {
			Correct &= Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose) == (Tick == 2);
			return true;
		}, NoOp, NoOp, [](u64) {}).has_value();
	}
	return Expect("a pose publishes only the roster that was steered on the same tick", Correct && Poses == 1);
}

// Runs one monster through the given frames. A negative frame is paused at that wall time.
std::vector<Visit> RunFrames(const std::vector<std::chrono::milliseconds>& Frames, bool& Correct)
{
	Driver TickDriver(Start);
	WorkerMonsterTicks Ticks;
	std::vector<WorkerCombatant> Roster;
	std::vector<Visit> Visits;
	for (const auto Frame : Frames)
	{
		const bool Paused = Frame.count() < 0;
		const auto Time = Paused ? -Frame : Frame;
		Correct &= TickDriver.Advance(Start + Time, Paused, NoOp, NoOp, [&](u64 Tick) {
			return Ticks.Prepare(TickDriver.Authority(), Roster, [](auto& Lives) { Lives.push_back({5, 1}); },
				[&](WorkerCombatant Life) { Visits.push_back({Tick, Life.Id, false}); });
		}, [](u64, u32) { return true; }, [&](u64 Tick) {
			return Ticks.Publish(TickDriver.Authority(), Tick, Roster,
				[&](WorkerCombatant Life) { Visits.push_back({Tick, Life.Id, true}); });
		}, NoOp, NoOp, [](u64) {}).has_value();
	}
	return Visits;
}

bool CheckFramePartitions()
{
	bool Correct = true;
	std::vector<std::chrono::milliseconds> Regular;
	for (auto Time = 20ms; Time <= 160ms; Time += 20ms)
	{
		Regular.push_back(Time);
	}
	const std::vector<std::chrono::milliseconds> CatchUp{80ms, 160ms};
	// The first frame after a pause rebases without a tick.
	const std::vector<std::chrono::milliseconds> Paused{20ms, 40ms, 60ms, -3060ms, -3080ms, 3100ms, 3120ms, 3140ms, 3160ms,
		3180ms, 3200ms};

	const auto Expected = RunFrames(Regular, Correct);
	std::vector<Visit> Steps;
	for (u64 Tick = 1; Tick <= 8; ++Tick)
	{
		Steps.push_back({Tick, 5, false});
		Steps.push_back({Tick, 5, true});
	}
	bool Passed = Expect("a monster is steered and published once per tick", Correct && Expected == Steps);
	Passed &= Expect("catch-up frames and pauses give the same steering timeline",
		RunFrames(CatchUp, Correct) == Expected && RunFrames(Paused, Correct) == Expected && Correct);
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckTickPass();
	Passed &= CheckPoseNeedsPreparedTick();
	Passed &= CheckFramePartitions();
	if (Passed)
	{
		std::puts("Worker monster tick checks passed");
	}
	return Passed;
}
}
