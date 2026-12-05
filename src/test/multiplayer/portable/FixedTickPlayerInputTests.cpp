#include "../../../xrGame/Multiplayer/FixedTickPlayerInput.h"

#include <cstdio>
#include <limits>
#include <vector>

namespace FixedTickPlayerInputTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using Ipc::MapActor;
using Ipc::MapGameplayInput;
using namespace std::chrono_literals;

constexpr MapActor FirstActor{1, 2, {3, 4, 5}};
constexpr MapActor SecondActor{2, 2, {4, 4, 5}};
constexpr u32 Epoch = 7;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

MapGameplayInput Move(u32 Sequence, MapActor Actor = FirstActor, u32 ConnectionEpoch = Epoch)
{
	return {Actor, ConnectionEpoch, {Sequence, std::numeric_limits<u32>::max(), 127, 0, 0, 0, 0}};
}

bool CheckBudgetAndAcknowledgement()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	FixedTickPlayerInput First(Map, FirstActor, Epoch);
	FixedTickPlayerInput Second(Map, SecondActor, Epoch);
	bool Passed = Expect("only the correct actor binding stages input before a tick",
		Second.Stage(Move(512, SecondActor)) && !First.Stage(Move(1, SecondActor)) &&
		!First.Select() && !Second.Select() && !First.LastApplied() && !Second.LastApplied());
	std::optional<FixedTickCommand> FirstSelection;
	std::optional<FixedTickCommand> SecondSelection;
	std::vector<FixedTickCommand> Executed;
	std::vector<u32> FirstPublished;
	int SecondPublished = 0;
	bool HooksPassed = true;
	const auto Execute = [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Boundary && Context.Tick == 1)
		{
			HooksPassed &= !First.Select() && !Second.Select();
			for (u32 Sequence = 1; Sequence <= 512; ++Sequence)
			{
				HooksPassed &= First.Stage(Move(Sequence));
			}
			auto Invalid = Move(514);
			Invalid.Command.Forward = -128;
			HooksPassed &= !First.Stage(Invalid) && !First.Stage(Move(512)) && !First.Stage(Move(500));
		}
		if (Context.Phase == TickPhase::Decisions)
		{
			FirstSelection = First.Select();
			SecondSelection = Second.Select();
			HooksPassed &= FirstSelection == FixedTickCommand{Context.Tick, Move(Context.Tick == 1 ? 512u : 513u)} &&
				SecondSelection == FixedTickCommand{Context.Tick, Move(512, SecondActor)} && !First.Select() && !Second.Select();
		}
		if (Context.Phase == TickPhase::Prepare && Context.Tick == 1)
		{
			HooksPassed &= First.Stage(Move(513)) && !First.Select() && !First.LastApplied() && !Second.LastApplied();
		}
		if (Context.Phase == TickPhase::Physics && Context.PhysicsSubstep == 3 && FirstSelection && SecondSelection)
		{
			Executed.push_back(*FirstSelection);
			Executed.push_back(*SecondSelection);
			auto Altered = *FirstSelection;
			Altered.Input.Command.Forward = 0;
			HooksPassed &= !First.RecordExecution(*SecondSelection) && !First.RecordExecution(Altered) &&
				First.RecordExecution(*FirstSelection) &&
				Second.RecordExecution(*SecondSelection) && !First.RecordExecution(*FirstSelection);
		}
		if (Context.Phase == TickPhase::ResolveAndCommit)
		{
			const std::optional<u32> Expected = Context.Tick == 1 ? std::nullopt : std::optional(Context.Tick == 2 ? 512u : 513u);
			HooksPassed &= First.LastApplied() == Expected;
		}
		return true;
	};
	const auto Publish = [&](u64) {
		if (const auto Ack = First.LastApplied())
		{
			FirstPublished.push_back(*Ack);
		}
		SecondPublished += Second.LastApplied() == 512;
		HooksPassed &= !First.Select() && !Second.Select() && FirstSelection && !First.RecordExecution(*FirstSelection);
	};
	const auto Part = Map.TickFixedPhases(19ms, Execute, Publish);
	const auto Overload = Map.TickFixedPhases(161ms, Execute, Publish);
	Passed &= Expect("a command flood and future client timestamps still allow one selection per player on each due tick",
		Part == FixedStepClock::Update{0, 0, 19ms, 0ns} && Overload == FixedStepClock::Update{4, 4, 80ms, 20ms} &&
		Executed.size() == 8 && HooksPassed);
	Passed &= Expect("the committed tick acknowledges the command that ran even if a newer command arrived mid-tick",
		FirstPublished == std::vector<u32>{512, 513, 513, 513} && SecondPublished == 4);
	return Passed;
}

bool CheckExpiryAndBinding()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	FixedTickPlayerInput Lane(Map, FirstActor, Epoch);
	constexpr MapActor ReplacementActor{FirstActor.Profile, FirstActor.LeaseGeneration + 1, {3, 5, 6}};
	FixedTickPlayerInput Replacement(Map, ReplacementActor, Epoch + 1);
	FixedTickPlayerInput Unused(Map, SecondActor, Epoch);
	bool Passed = Expect("a wrapped serial replaces held input and stale leases, bodies or epochs cannot stage it",
		Lane.Stage(Move(u32(-1))) && Lane.Stage(Move(0)) && !Lane.Stage(Move(u32(-1))) && !Lane.Stage(Move(0x80000000u)) &&
		!Lane.Stage(Move(1, FirstActor, Epoch - 1)) && !Lane.Stage(Move(1, {FirstActor.Profile, FirstActor.LeaseGeneration + 1, FirstActor.Body})) &&
		!Lane.Stage(Move(1, {FirstActor.Profile, FirstActor.LeaseGeneration, ReplacementActor.Body})) &&
		!Replacement.Stage(Move(0)) && !Lane.LastApplied() && !Replacement.LastApplied() && Unused.Stage(Move(1, SecondActor)));
	int Selected = 0;
	int Neutral = 0;
	bool HooksPassed = true;
	const auto Execute = [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Decisions)
		{
			if (const auto Command = Lane.Select())
			{
				++Selected;
				HooksPassed &= Command->Input == Move(0) && Lane.RecordExecution(*Command);
			}
			else
			{
				++Neutral;
			}
			HooksPassed &= !Replacement.Select();
			if (Context.Tick == 13)
			{
				HooksPassed &= !Unused.Select() && !Unused.LastApplied();
			}
		}
		return true;
	};
	const auto Publish = [](u64) {};
	(void)Map.TickFixedPhases(80ms, Execute, Publish);
	(void)Map.TickFixedPhases(80ms, Execute, Publish);
	(void)Map.TickFixedPhases(80ms, Execute, Publish);
	Passed &= Expect("held input runs only through the grace window and a replay cannot keep it alive",
		!Lane.Stage(Move(0)) && Map.TickFixedPhases(20ms, Execute, Publish) == FixedStepClock::Update{1, 13, 0ns, 0ns} &&
		Selected == 12 && Neutral == 1 && HooksPassed && Lane.LastApplied() == 0 && !Replacement.LastApplied() && !Unused.LastApplied());
	Passed &= Expect("a fresh life can use the same serial without changing the prior life's acknowledgement",
		Replacement.Stage(Move(0, ReplacementActor, Epoch + 1)) &&
		Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
			if (Context.Phase == TickPhase::Decisions)
			{
				const auto Command = Replacement.Select();
				return Command == FixedTickCommand{14, Move(0, ReplacementActor, Epoch + 1)} && Command &&
					!Lane.RecordExecution(*Command) && Replacement.RecordExecution(*Command);
			}
			return true;
		}, Publish) == FixedStepClock::Update{1, 14, 0ns, 0ns} && Lane.LastApplied() == 0 && Replacement.LastApplied() == 0);
	bool UnphasedRejected = false;
	const auto Unphased = Map.TickFixed(20ms, [&](u64) {
		UnphasedRejected = !Replacement.Select();
		return true;
	});
	Passed &= Expect("an unphased update does not grant a player budget or replace the last acknowledgement",
		Unphased == FixedStepClock::Update{1, 15, 0ns, 0ns} && UnphasedRejected && Replacement.LastApplied() == 0);
	return Passed;
}

bool CheckUnexecutedAndAbortedCommands()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	FixedTickPlayerInput Lane(Map, FirstActor, Epoch);
	std::optional<FixedTickCommand> Selection;
	std::optional<FixedTickCommand> Skipped;
	std::optional<FixedTickCommand> Aborted;
	bool HooksPassed = true;
	const auto Execute = [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Decisions)
		{
			Selection = Lane.Select();
			HooksPassed &= Selection == FixedTickCommand{Context.Tick, Move(static_cast<u32>(Context.Tick))};
		}
		if (Context.Phase == TickPhase::Physics && Context.PhysicsSubstep == 3 && Selection)
		{
			if (Context.Tick == 2)
			{
				Skipped = Selection;
			}
			else
			{
				if (Context.Tick == 3)
				{
					Aborted = Selection;
				}
				HooksPassed &= Lane.RecordExecution(*Selection);
			}
		}
		return Context.Tick != 3 || Context.Phase != TickPhase::ResolveAndCommit;
	};
	std::vector<std::optional<u32>> Published;
	const auto Publish = [&](u64) { Published.push_back(Lane.LastApplied()); };
	const bool StagedAtBoundary = Lane.Stage(Move(1));
	const auto Deferred = Map.TickFixedPhases(20ms, [&](TickPhaseContext) {
		HooksPassed &= !Lane.Select();
		return false;
	}, Publish);
	bool Passed = Expect("a deferred boundary and input receipt leave acknowledgement unchanged",
		StagedAtBoundary && Deferred == FixedStepClock::Update{0, 0, 20ms, 0ns} &&
		Published.empty() && !Lane.LastApplied());
	const auto Applied = Map.TickFixedPhases(0ns, Execute, Publish);
	Passed &= Expect("a committed tick can acknowledge its execution", Applied == FixedStepClock::Update{1, 1, 0ns, 0ns} && Lane.LastApplied() == 1);
	const bool Staged = Lane.Stage(Move(2));
	const auto Unused = Map.TickFixedPhases(20ms, Execute, Publish);
	Passed &= Expect("a selected command that never runs stays unacknowledged",
		Staged && Unused == FixedStepClock::Update{1, 2, 0ns, 0ns} && Skipped && !Lane.RecordExecution(*Skipped) && Lane.LastApplied() == 1);
	const bool StagedThird = Lane.Stage(Move(3));
	const auto Failed = Map.TickFixedPhases(20ms, Execute, Publish);
	Passed &= Expect("a command that runs in an aborted tick stays unacknowledged",
		StagedThird && Failed == FixedStepClock::Update{0, 2, 0ns, 0ns} && Aborted && !Lane.RecordExecution(*Aborted) &&
		Lane.LastApplied() == 1 && Published == std::vector<std::optional<u32>>{1, 1} && HooksPassed);
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckBudgetAndAcknowledgement();
	Passed &= CheckExpiryAndBinding();
	Passed &= CheckUnexecutedAndAbortedCommands();
	return Passed;
}
}

