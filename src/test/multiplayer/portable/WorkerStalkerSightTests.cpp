#include "../../../Include/xrRender/AnimationTrackClock.h"
#include "../../../xrGame/Multiplayer/WorkerCombatScores.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerSight.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace WorkerStalkerSightTests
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

bool CheckPosePass()
{
	constexpr std::array Roster{WorkerCombatant{2, 1}, WorkerCombatant{4, 2}, WorkerCombatant{9, 3}, WorkerCombatant{11, 4}};
	constexpr auto Retiring = Roster[2];
	constexpr auto ReplacedDuringAnimation = Roster[3];
	Driver TickDriver(Start);
	WorkerStalkerSight Sight;
	std::vector<int> Order;
	WorkerCombatant LastLife = Retiring;
	bool VisualChanged = false;
	u32 Substeps = 0;
	bool Correct = true;
	const auto Run = [&](u64 Tick) {
		return Sight.Run(TickDriver.Authority(), Tick, Roster, [&](WorkerCombatant Life) {
			Correct &= Substeps == PhysicsSubsteps;
			Order.push_back(Life.Id);
			if (Life == Retiring)
			{
				++LastLife.Birth;
			}
		}, [&] {
			Order.push_back(30);
		}, [&](WorkerCombatant Life, WorkerStalkerSightStep Step) {
			if (Life.Id == LastLife.Id && Life.Birth != LastLife.Birth)
			{
				return false;
			}
			Correct &= Step.Seconds == .02f;
			Order.push_back(40 + Life.Id);
			VisualChanged |= Life == ReplacedDuringAnimation;
			return true;
		}, [&](WorkerCombatant Life, WorkerStalkerSightStep Step) {
			Correct &= Life != Retiring;
			if (Life == ReplacedDuringAnimation)
			{
				Correct &= VisualChanged;
				return false;
			}
			Correct &= Order.size() >= Roster.size() && Step.Tick == 1;
			Order.push_back(10 + Life.Id);
			return true;
		}, [&](WorkerCombatant Life) {
			// Only the first live stalker is armed. The other still updates sight.
			if (Life == Roster.front())
			{
				Order.push_back(20 + Life.Id);
			}
			else
			{
				Correct &= Life == Roster[1];
			}
		});
	};

	Correct &= !Run(1);
	const auto Result = TickDriver.Advance(Start + 20ms, false, NoOp, [&](u64 Tick) {
		Correct &= !Run(Tick);
		return true;
	}, NoOp, [&](u64 Tick, u32 Substep) {
		Substeps = Substep;
		Correct &= !Run(Tick);
		return true;
	}, [&](u64 Tick) {
		Correct &= !Run(Tick + 1);
		Correct &= Run(Tick);
		Correct &= !Run(Tick);
		return true;
	}, [&](u64 Tick) {
		Correct &= !Run(Tick) && Order == std::vector{2, 4, 9, 11, 30, 42, 12, 22, 44, 14, 51};
		return true;
	}, NoOp, NoOp);

	return Expect("pose history records targets, then advances each live visual before aim and muzzle capture",
		Correct && Result && TickDriver.CompletedTick() == 1);
}

struct PoseSample
{
	u64 Tick;
	u32 Time;
	f32 Yaw;
	f32 Recoil;
	f32 TrackTime;

	bool operator==(const PoseSample&) const = default;
};

std::vector<PoseSample> SampleAim(const std::vector<std::chrono::milliseconds>& Frames, bool& Correct)
{
	constexpr std::array Roster{WorkerCombatant{2, 1}};
	Driver TickDriver(Start);
	WorkerStalkerSight Sight;
	std::vector<PoseSample> Samples;
	PoseSample State{0, 0, 0.f, 1.f, 0.f};
	AnimationTrackClock Tracks;
	Tracks.SetFixedPlayback(true, 0);
	for (const auto Frame : Frames)
	{
		const auto Result = TickDriver.Advance(Start + Frame, false, NoOp, NoOp, NoOp, [](u64, u32) { return true; },
			[&](u64 Tick) {
				return Sight.Run(TickDriver.Authority(), Tick, Roster, [](WorkerCombatant) {}, [] {},
					[&](WorkerCombatant, WorkerStalkerSightStep Step) {
						Correct &= !Tracks.AdvanceFrame(static_cast<u32>(Frame.count()), [](u32) { return true; });
						return Tracks.AdvanceTick(Step.Tick, [&] { State.TrackTime += Step.Seconds; });
					}, [&](WorkerCombatant, WorkerStalkerSightStep Step) {
						Correct &= Step.Seconds == .02f && Step.Tick == Tick;
						State = {Step.Tick, Step.Milliseconds, State.Yaw + Step.Seconds, State.Recoil - Step.Seconds, State.TrackTime};
						return true;
					}, [&](WorkerCombatant) {
						Samples.push_back(State);
					});
			}, NoOp, NoOp, NoOp);
		Correct &= Result.has_value();
	}
	return Samples;
}

bool CheckTickTime()
{
	bool Correct = true;
	const auto Partitioned = SampleAim({3ms, 19ms, 20ms, 40ms, 60ms, 79ms, 80ms}, Correct);
	const auto CatchUp = SampleAim({80ms}, Correct);
	return Expect("catch-up and partitioned frames produce the same fixed tracks, look, recoil and muzzle sequence",
		Correct && Partitioned == CatchUp && CatchUp.size() == 4 &&
		CatchUp.back().Tick == 4 && CatchUp.back().Time == 80 &&
		std::abs(CatchUp.back().Yaw - .08f) < .00001f && std::abs(CatchUp.back().Recoil - .92f) < .00001f &&
		std::abs(CatchUp.back().TrackTime - .08f) < .00001f);
}

bool CheckPauseAndPhysicsFailure()
{
	constexpr std::array Roster{WorkerCombatant{2, 1}};
	Driver TickDriver(Start);
	WorkerStalkerSight Sight;
	std::vector<u32> Times;
	u32 Captures = 0;
	u32 TrackUpdates = 0;
	const auto Advance = [&](std::chrono::milliseconds Time, bool Paused, bool PhysicsSucceeded) {
		return TickDriver.Advance(Start + Time, Paused, NoOp, NoOp, NoOp, [&](u64, u32 Substep) {
			return Substep != PhysicsSubsteps || PhysicsSucceeded;
		}, [&](u64 Tick) {
			return Sight.Run(TickDriver.Authority(), Tick, Roster, [](WorkerCombatant) {}, [] {},
				[&](WorkerCombatant, WorkerStalkerSightStep) {
					++TrackUpdates;
					return true;
				},
				[&](WorkerCombatant, WorkerStalkerSightStep Step) {
					Times.push_back(Step.Milliseconds);
					return true;
				}, [&](WorkerCombatant) {
					++Captures;
				});
		}, NoOp, NoOp, NoOp);
	};

	(void)Advance(100ms, true, true);
	(void)Advance(200ms, false, true);
	bool Passed = Expect("pausing and resuming cannot advance sight or capture a muzzle without another due tick",
		Times.empty() && Captures == 0 && TrackUpdates == 0);
	(void)Advance(220ms, false, true);
	(void)Advance(240ms, false, false);
	Passed &= Expect("the first resumed tick uses simulation time and failed physics cannot reach sight or muzzle capture",
		TickDriver.CompletedTick() == 1 && Times == std::vector<u32>{20} && Captures == 1 && TrackUpdates == 1);
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckPosePass();
	Passed &= CheckTickTime();
	Passed &= CheckPauseAndPhysicsFailure();
	return Passed;
}
}

