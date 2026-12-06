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

enum class Stage { Steer, Pose, Events };

struct Visit
{
	u64 Tick;
	u16 Id;
	Stage Pass;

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
	const auto Record = [&](u64 Tick, Stage Pass) {
		return [&, Tick, Pass](WorkerCombatant Life) { Visits.push_back({Tick, Life.Id, Pass}); };
	};
	const auto Prepare = [&](u64 Tick) {
		return Ticks.Prepare(TickDriver.Authority(), Roster, Collect(Tick), Record(Tick, Stage::Steer));
	};
	const auto Publish = [&](u64 Tick, u64 Stamp) {
		return Ticks.Publish(TickDriver.Authority(), Tick, Roster, Record(Stamp, Stage::Pose));
	};
	const auto FireEvents = [&](u64 Tick, u64 Stamp) {
		return Ticks.FireEvents(TickDriver.Authority(), Tick, Roster, Record(Stamp, Stage::Events));
	};

	for (u64 Frame = 1; Frame <= 3; ++Frame)
	{
		Correct &= TickDriver.Advance(Start + std::chrono::milliseconds(Frame * 20), false, NoOp, [&](u64 Tick) {
			Correct &= !Prepare(Tick) && !FireEvents(Tick, Tick);
			return true;
		}, [&](u64 Tick) {
			Correct &= !Publish(Tick, Tick) && !FireEvents(Tick, Tick);
			Correct &= Prepare(Tick);
			Correct &= !Prepare(Tick);
			return true;
		}, [&](u64 Tick, u32) {
			Correct &= !Prepare(Tick) && !Publish(Tick, Tick) && !FireEvents(Tick, Tick);
			return true;
		}, [&](u64 Tick) {
			// Events wait for the solved poses of the same tick.
			Correct &= !FireEvents(Tick, Tick);
			Correct &= !Publish(Tick + 1, Tick);
			Correct &= Publish(Tick, Tick);
			Correct &= !Publish(Tick, Tick);
			Correct &= !FireEvents(Tick + 1, Tick);
			Correct &= FireEvents(Tick, Tick);
			Correct &= !FireEvents(Tick, Tick);
			return true;
		}, [&](u64 Tick) {
			Correct &= !Publish(Tick, Tick) && !FireEvents(Tick, Tick);
			return true;
		}, [&](u64 Tick) {
			Correct &= !Prepare(Tick) && !FireEvents(Tick, Tick);
			return true;
		}, [](u64) {}).has_value();
	}

	std::vector<Visit> Expected;
	const std::vector<std::vector<u16>> Rosters{{2, 4, 9}, {2, 4, 6, 9}, {2, 6, 9}};
	for (u64 Tick = 1; Tick <= 3; ++Tick)
	{
		for (const auto Pass : {Stage::Steer, Stage::Pose, Stage::Events})
		{
			for (const auto Id : Rosters[Tick - 1])
			{
				Expected.push_back({Tick, Id, Pass});
			}
		}
	}
	return Expect("each tick steers the current roster in Prepare, then publishes its poses and fires its animation events in "
		"PoseHistory, in ID order",
		Correct && Visits == Expected && TickDriver.CompletedTick() == 3);
}

bool CheckStagesFollowTheTick()
{
	Driver TickDriver(Start);
	WorkerMonsterTicks Ticks;
	std::vector<WorkerCombatant> Roster;
	u32 Poses = 0;
	u32 Events = 0;
	bool Correct = true;
	const auto Pose = [&](WorkerCombatant) { ++Poses; };
	const auto Fire = [&](WorkerCombatant) { ++Events; };
	const auto Collect = [](auto& Lives) { Lives.push_back({3, 1}); };

	// The pass starts after Prepare of the first tick, so that tick has no steered roster to publish or animate.
	Correct &= TickDriver.Advance(Start + 20ms, false, NoOp, NoOp, NoOp, [](u64, u32) { return true; }, [&](u64 Tick) {
		Correct &= !Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose);
		Correct &= !Ticks.FireEvents(TickDriver.Authority(), Tick, Roster, Fire);
		return true;
	}, NoOp, NoOp, [](u64) {}).has_value();

	// The second tick runs every stage. The third skips Prepare and must not reuse the second roster. The fourth
	// prepares but publishes nothing, so its animation events have no solved poses to read.
	for (const auto Time : {40ms, 60ms, 80ms})
	{
		Correct &= TickDriver.Advance(Start + Time, false, NoOp, NoOp, [&](u64 Tick) {
			if (Tick != 3)
			{
				Correct &= Ticks.Prepare(TickDriver.Authority(), Roster, Collect, [](WorkerCombatant) {});
			}
			return true;
		}, [](u64, u32) { return true; }, [&](u64 Tick) {
			if (Tick != 4)
			{
				Correct &= Ticks.Publish(TickDriver.Authority(), Tick, Roster, Pose) == (Tick == 2);
			}
			Correct &= Ticks.FireEvents(TickDriver.Authority(), Tick, Roster, Fire) == (Tick == 2);
			return true;
		}, NoOp, NoOp, [](u64) {}).has_value();
	}
	return Expect("poses publish only the roster steered on the same tick, and events fire only after those poses",
		Correct && Poses == 1 && Events == 1);
}

// Runs one monster through the given frames. A negative frame is paused at that wall time.
std::vector<Visit> RunFrames(const std::vector<std::chrono::milliseconds>& Frames, bool& Correct)
{
	Driver TickDriver(Start);
	WorkerMonsterTicks Ticks;
	std::vector<WorkerCombatant> Roster;
	std::vector<Visit> Visits;
	const auto Record = [&](u64 Tick, Stage Pass) {
		return [&, Tick, Pass](WorkerCombatant Life) { Visits.push_back({Tick, Life.Id, Pass}); };
	};
	for (const auto Frame : Frames)
	{
		const bool Paused = Frame.count() < 0;
		const auto Time = Paused ? -Frame : Frame;
		Correct &= TickDriver.Advance(Start + Time, Paused, NoOp, NoOp, [&](u64 Tick) {
			return Ticks.Prepare(TickDriver.Authority(), Roster, [](auto& Lives) { Lives.push_back({5, 1}); },
				Record(Tick, Stage::Steer));
		}, [](u64, u32) { return true; }, [&](u64 Tick) {
			return Ticks.Publish(TickDriver.Authority(), Tick, Roster, Record(Tick, Stage::Pose)) &&
				Ticks.FireEvents(TickDriver.Authority(), Tick, Roster, Record(Tick, Stage::Events));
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
		for (const auto Pass : {Stage::Steer, Stage::Pose, Stage::Events})
		{
			Steps.push_back({Tick, 5, Pass});
		}
	}
	bool Passed = Expect("a monster is steered, published and animated once per tick", Correct && Expected == Steps);
	Passed &= Expect("catch-up frames and pauses give the same animation timeline",
		RunFrames(CatchUp, Correct) == Expected && RunFrames(Paused, Correct) == Expected && Correct);
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckTickPass();
	Passed &= CheckStagesFollowTheTick();
	Passed &= CheckFramePartitions();
	if (Passed)
	{
		std::puts("Worker monster tick checks passed");
	}
	return Passed;
}
}
