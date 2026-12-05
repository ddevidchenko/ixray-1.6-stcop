#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerTargetHistory.h"

#include <cstdio>
#include <limits>
#include <vector>

namespace WorkerTargetHistoryTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;
using Driver = WorkerFixedTickDriver;
using Lead = std::optional<WorkerTargetPosition>;
constexpr Driver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };
constexpr WorkerCombatant Target{7, 11};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

struct SolvedHistory
{
	Driver TickDriver{Start};
	WorkerTargetHistory History;

	template <class Capture>
	auto Advance(std::chrono::milliseconds Time, Capture CaptureTick)
	{
		return TickDriver.Advance(Start + Time, false, NoOp, NoOp, NoOp, [](u64, u32) { return true; },
			CaptureTick, NoOp, NoOp, NoOp);
	}
};

std::vector<Lead> SampleMotion(const std::vector<std::chrono::milliseconds>& Frames, bool& Correct)
{
	SolvedHistory Run;
	const auto& Authority = Run.TickDriver.Authority();
	WorkerTargetPosition Solved{};
	std::vector<Lead> Samples;
	for (const auto Frame : Frames)
	{
		const auto Result = Run.TickDriver.Advance(Start + Frame, false, NoOp, NoOp, NoOp,
			[&](u64, u32) {
				Solved[0] += .125f;
				Solved[1] += .125f;
				Solved[2] -= .125f;
				return true;
			}, [&](u64 Tick) {
				Correct &= Run.History.Capture(Authority, Tick, [&](auto Record) {
					Correct &= Record(Target, Solved, 0);
				});
				Samples.push_back(Run.History.Lead(Authority, Target, 0));
				return true;
			}, NoOp, NoOp, NoOp);
		Correct &= Result.has_value();
	}
	return Samples;
}

bool CheckFixedMotion()
{
	bool Correct = true;
	const auto Partitioned = SampleMotion({3ms, 19ms, 20ms, 41ms, 60ms, 80ms}, Correct);
	const auto CatchUp = SampleMotion({80ms}, Correct);
	const Lead OneTick = WorkerTargetPosition{.375f, 0.f, -.375f};
	return Expect("equivalent frame partitions give the same one-tick horizontal lead from solved positions",
		Correct && Partitioned == CatchUp && CatchUp == std::vector<Lead>{{}, OneTick, OneTick, OneTick});
}

bool CheckLifetimes()
{
	SolvedHistory Run;
	const auto& Authority = Run.TickDriver.Authority();
	constexpr WorkerCombatant Replacement{Target.Id, Target.Birth + 1};
	constexpr WorkerCombatant Other{Target.Id + 1, Target.Birth};
	bool Correct = true;
	const auto Step = [&](int Tick, WorkerCombatant Life, Lead Position, Lead Expected) {
		const auto Result = Run.Advance(Tick * 20ms, [&](u64 Now) {
			Correct &= Run.History.Capture(Authority, Now, [&](auto Record) {
				if (Position)
				{
					Correct &= Record(Life, *Position, 0);
					Correct &= !Record(Life, {50.f, 0.f, 0.f}, 0);
				}
				Correct &= Record(Other, {0.f, 0.f, static_cast<f32>(Now) * -.5f}, 0);
			});
			Correct &= Run.History.Lead(Authority, Life, 0) == Expected;
			const Lead OtherLead = Tick == 1 || Tick == 8 ? Lead{} : Lead{WorkerTargetPosition{0.f, 0.f, -.5f}};
			Correct &= Run.History.Lead(Authority, Other, 0) == OtherLead;
			if (Life == Replacement)
			{
				Correct &= !Run.History.Lead(Authority, Target, 0);
			}
			return true;
		});
		Correct &= Result.has_value();
	};
	Step(1, Target, WorkerTargetPosition{}, {});
	Step(2, Target, WorkerTargetPosition{.25f, 0.f, 0.f}, WorkerTargetPosition{.25f, 0.f, 0.f});
	Step(3, Target, {}, {});
	Step(4, Target, WorkerTargetPosition{.5f, 0.f, 0.f}, {});
	Step(5, Replacement, WorkerTargetPosition{.75f, 0.f, 0.f}, {});
	Step(6, Replacement, WorkerTargetPosition{.75f, 0.f, 0.f}, WorkerTargetPosition{});
	(void)Run.Advance(140ms, [&](u64) {
		Correct &= !Run.History.Lead(Authority, Replacement, 0);
		return true;
	});
	Step(8, Replacement, WorkerTargetPosition{1.f, 0.f, 0.f}, {});
	return Expect("duplicate samples keep the first pose and missing ticks, missing samples and replacement lives restart history",
		Correct && Run.TickDriver.CompletedTick() == 8);
}

bool CheckDiscontinuities()
{
	SolvedHistory Run;
	const auto& Authority = Run.TickDriver.Authority();
	constexpr float Infinity = std::numeric_limits<float>::infinity();
	bool Correct = true;
	const auto Step = [&](int Tick, WorkerTargetPosition Position, u32 TransformRevision, bool Valid, Lead Expected) {
		(void)Run.Advance(Tick * 20ms, [&](u64 Now) {
			Correct &= Run.History.Capture(Authority, Now, [&](auto Record) {
				Correct &= Record(Target, Position, TransformRevision) == Valid;
			});
			Correct &= Run.History.Lead(Authority, Target, TransformRevision) == Expected;
			Correct &= !Run.History.Lead(Authority, Target, TransformRevision + 1);
			return true;
		});
	};
	Step(1, {0.f, 0.f, 0.f}, 0, true, {});
	Step(2, {.25f, 5.f, 0.f}, 0, true, {});
	Step(3, {.5f, 5.f, 0.f}, 0, true, WorkerTargetPosition{.25f, 0.f, 0.f});
	Step(4, {Infinity, 5.f, 0.f}, 0, false, {});
	Step(5, {.75f, 5.f, 0.f}, 0, true, {});
	Step(6, {10.f, 5.f, 10.f}, 0, true, {});
	Step(7, {10.25f, 5.f, 10.f}, 1, true, {});
	Step(8, {10.5f, 5.f, 10.f}, 1, true, WorkerTargetPosition{.25f, 0.f, 0.f});
	return Expect("invalid samples, large jumps and even small forced transforms restart the consecutive pair", Correct);
}

bool CheckCaptureWindow()
{
	SolvedHistory Run;
	const auto& Authority = Run.TickDriver.Authority();
	bool Correct = true;
	int Collections = 0;
	const auto Capture = [&](u64 Tick) {
		return Run.History.Capture(Authority, Tick, [&](auto Record) {
			++Collections;
			Correct &= !Run.History.Capture(Authority, Tick, [&](auto) { Correct = false; });
			Correct &= !Record({u16(-1), 1}, {}, 0);
			Correct &= !Record({Target.Id, 0}, {}, 0);
			Correct &= Record(Target, {static_cast<f32>(Tick) * .25f, 0.f, 0.f}, 0);
			Correct &= !Run.History.Lead(Authority, Target, 0);
		});
	};

	const auto Advance = [&](std::chrono::milliseconds Time, bool Paused, bool Solve) {
		return Run.TickDriver.Advance(Start + Time, Paused, [&](u64 Tick) {
			Correct &= !Capture(Tick) && !Run.History.Lead(Authority, Target, 0);
			return true;
		}, NoOp, NoOp, [=](u64, u32 Substep) {
			return Substep != PhysicsSubsteps || Solve;
		}, [&](u64 Tick) {
			Correct &= !Capture(Tick + 1);
			Correct &= Capture(Tick);
			Correct &= !Capture(Tick);
			const Lead Expected = Tick == 1 ? Lead{} : Lead{WorkerTargetPosition{.25f, 0.f, 0.f}};
			Correct &= Run.History.Lead(Authority, Target, 0) == Expected;
			return true;
		}, [&](u64) {
			Correct &= !Run.History.Lead(Authority, Target, 0);
			return true;
		}, NoOp, NoOp);
	};

	Correct &= !Capture(1);
	(void)Advance(20ms, false, true);
	(void)Advance(120ms, true, true);
	(void)Advance(220ms, false, true);
	Correct &= Collections == 1;
	(void)Advance(240ms, false, true);
	(void)Advance(260ms, false, false);
	return Expect("history is sealed in pose history, ignores paused and aborted ticks, and leads from adjacent simulation ticks",
		Correct && Collections == 2 && Run.TickDriver.CompletedTick() == 2);
}
}

bool Run()
{
	bool Passed = CheckFixedMotion();
	Passed &= CheckLifetimes();
	Passed &= CheckDiscontinuities();
	Passed &= CheckCaptureWindow();
	return Passed;
}
}

