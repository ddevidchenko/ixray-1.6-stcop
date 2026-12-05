#include "../../../xrGame/Multiplayer/FixedTickPlayerInput.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"

#include <cstdio>
#include <vector>

namespace WorkerMovementTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr Ipc::MapActor Actor{13, 3, {7, 5, 2}};
constexpr u32 Epoch = 2;
constexpr Ipc::MapGameplayInput Move{Actor, Epoch, {0, 900, 127, 0, 16384, -8192, static_cast<u16>(HeldButton::Fire)}};
constexpr Ipc::MapGameplayInput Turn{Actor, Epoch, {1, 1, 0, 0, 32768, 0, 0}};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "Worker movement: %s\n", Detail);
	}
	return Passed;
}

class Worker
{
public:
	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused = false)
	{
		return Driver.Advance(Now, Paused, [](u64) { return true; }, [&](u64) {
			Lane.PrepareMovement([&](std::optional<UserCommand>) { WrongPhase = true; return true; });
			return true;
		}, [&](u64 Tick) {
			const auto Apply = [&](std::optional<UserCommand> Command) {
				Prepared.push_back(Tick);
				Acceleration = CanMove && Command ? Command->Forward : 0;
				return CanMove;
			};
			Lane.PrepareMovement(Apply);
			Lane.PrepareMovement(Apply);
			return true;
		}, [&](u64, u32 Substep) {
			Lane.PrepareMovement([&](std::optional<UserCommand>) { WrongPhase = true; return true; });
			Position += Acceleration;
			return !FailPhysics || Substep != 2;
		}, [&](u64) {
			SolvedPositions.push_back(Position);
			return true;
		}, [&](u64) {
			Consumed.push_back(Lane.AppliedThisTick());
			BeforeCommit.push_back(Lane.LastApplied());
			return true;
		}, [](u64) { return true; }, [&](u64) {
			Published.push_back(Lane.LastApplied());
			NoAppliedOutsideTick &= !Lane.AppliedThisTick();
		});
	}

	WorkerFixedTickDriver Driver{Start};
	FixedTickPlayerInput Lane{Driver.Authority(), Actor, Epoch};
	std::vector<u64> Prepared;
	std::vector<int> SolvedPositions;
	std::vector<std::optional<UserCommand>> Consumed;
	std::vector<std::optional<u32>> BeforeCommit;
	std::vector<std::optional<u32>> Published;
	bool CanMove = true;
	bool FailPhysics = false;
	bool WrongPhase = false;
	bool NoAppliedOutsideTick = true;

private:
	int Acceleration = 0;
	int Position = 0;
};

bool CheckCatchUpAndPause()
{
	Worker Host;
	bool Passed = Expect("staging and frames without a due tick do not run movement or acknowledge it",
		Host.Lane.Stage(Move) && !Host.Lane.LastApplied() && Host.Advance(Start + 19ms).has_value() &&
		Host.Prepared.empty() && Host.Published.empty());
	Passed &= Expect("pause leaves input queued and resuming discards elapsed wall time",
		Host.Advance(Start + 1s, true).has_value() && Host.Advance(Start + 2s).has_value() && Host.Prepared.empty());
	Passed &= Expect("each catch-up tick prepares once and the solver and weapons see that tick's input",
		Host.Advance(Start + 2080ms) == FixedStepClock::Update{4, 4} &&
		Host.Prepared == std::vector<u64>{1, 2, 3, 4} && Host.SolvedPositions == std::vector<int>{381, 762, 1143, 1524} &&
		Host.Consumed == std::vector<std::optional<UserCommand>>(4, Move.Command) && !Host.WrongPhase);
	Passed &= Expect("the applied serial becomes public only after the tick completes",
		Host.BeforeCommit == std::vector<std::optional<u32>>{{}, 0, 0, 0} &&
		Host.Published == std::vector<std::optional<u32>>(4, 0) && Host.NoAppliedOutsideTick);
	Passed &= Expect("a duplicate does not postpone neutral movement and release after twelve committed ticks",
		!Host.Lane.Stage(Move) && Host.Advance(Start + 2160ms).has_value() &&
		Host.Advance(Start + 2240ms).has_value() && Host.Advance(Start + 2260ms).has_value() &&
		Host.SolvedPositions.size() == 13 && Host.SolvedPositions[11] == Host.SolvedPositions[12] &&
		!Host.Consumed.back() && Host.Published.back() == 0);
	return Passed;
}

bool CheckSkippedAndAborted()
{
	Worker Host;
	bool Passed = Expect("the first moving command reaches tick 1", Host.Lane.Stage(Move) && Host.Advance(Start + 20ms).has_value() &&
		Host.Lane.LastApplied() == 0);
	Host.CanMove = false;
	Passed &= Expect("a staged command that the actor cannot apply is neither used by Weapons nor acknowledged",
		Host.Lane.Stage(Turn) && Host.Advance(Start + 40ms).has_value() && Host.Consumed.size() == 2 &&
		!Host.Consumed.back() && Host.Lane.LastApplied() == 0);
	Host.CanMove = true;
	Passed &= Expect("a look-only command is acknowledged when the actor can apply it",
		Host.Advance(Start + 60ms).has_value() && Host.Consumed.size() == 3 && Host.Consumed.back() == Turn.Command &&
		Host.Lane.LastApplied() == 1);
	auto Interrupted = Move;
	Interrupted.Command.Sequence = 2;
	Host.FailPhysics = true;
	Passed &= Expect("a movement attempt on an aborted physics tick neither replaces the acknowledgement nor replays",
		Host.Lane.Stage(Interrupted) && !Host.Advance(Start + 80ms) && !Host.Driver.IsReady() && !Host.Advance(Start + 100ms) &&
		Host.Driver.CompletedTick() == 3 && Host.Prepared == std::vector<u64>{1, 2, 3, 4} &&
		Host.Published == std::vector<std::optional<u32>>{0, 0, 1} && Host.Lane.LastApplied() == 1);
	return Passed;
}
}

bool Run()
{
	const bool CatchUp = CheckCatchUpAndPause();
	return CheckSkippedAndAborted() && CatchUp;
}
}

