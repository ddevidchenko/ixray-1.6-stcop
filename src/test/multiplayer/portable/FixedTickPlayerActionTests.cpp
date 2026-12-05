#include "../../../xrGame/Multiplayer/FixedTickPlayerActions.h"

#include <cstdio>
#include <vector>

namespace FixedTickPlayerActionTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr Ipc::MapActor Actor{1, 2, {3, 4, 5}};
constexpr Ipc::MapActor OtherActor{2, 2, {4, 4, 5}};
constexpr u32 Epoch = 7;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

PlayerActionInput Edge(u32 Id, InputActionKind Kind = InputActionKind::Jump, u8 Parameter = 0)
{
	return {Actor, Epoch, {Id, 120, Kind, Parameter}};
}

bool ConfirmSubmittedResults(FixedTickPlayerActions& Actions, std::size_t Expected)
{
	for (std::size_t Index = 0; Index < Expected; ++Index)
	{
		const auto Submission = Actions.PeekSubmission();
		if (!Submission || !Actions.ConfirmSubmission(*Submission))
		{
			return false;
		}
	}
	return !Actions.PeekSubmission();
}

// Use the worker's ordinary fixed-tick service, including ticks with no new actions.
void ServiceThrough(AuthoritativeMap& Map, FixedTickPlayerActions& Actions, u64 LastTick)
{
	for (u64 Tick = Map.CompletedFixedTick(); Tick < LastTick; ++Tick)
	{
		(void)Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
			if (Context.Phase == TickPhase::Weapons)
			{
				(void)Actions.RunNext([](u64, const InputAction&) { return ActionDecision{true, 0, {}}; });
			}
			return true;
		}, [](u64) {});
	}
}

bool CheckRetryAndPublication()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	FixedTickPlayerActions Actions(Map, Actor, Epoch, 8);
	const auto Shot = Edge(0, InputActionKind::FirePress);
	const auto Reload = Edge(1, InputActionKind::Reload);
	const InputAction OutOfOrder[]{Reload.Action, Shot.Action, Shot.Action};
	std::vector<ActionReceipt> Receipts;
	xr_array<u8, 186> Bytes;
	const auto Size = Wire::EncodePlayerInput({{42, 1, Epoch}, 1, Actor.Body}, {}, OutOfOrder, Bytes);
	if (!Expect("the retry fixture encodes an actions-only packet", Size.has_value()))
	{
		return false;
	}
	const auto Packet = Wire::PlayerInput::Decode(xr_span(Bytes).first(*Size));
	if (!Expect("the retry fixture uses decoded redundant wire actions", Packet.has_value()))
	{
		return false;
	}
	for (const auto& Edge : Packet->GetRecords().GetActions())
	{
		Receipts.push_back(Actions.Stage({Actor, Epoch, Edge}));
	}
	bool Passed = Expect("the first payload wins and pending retries have no acknowledgement",
		Receipts == std::vector<ActionReceipt>{{ActionReceiptStatus::Queued, {}}, {ActionReceiptStatus::Queued, {}}, {ActionReceiptStatus::Retry, {}}} &&
		Actions.Stage(Edge(0, InputActionKind::Equip, 3)) == ActionReceipt{ActionReceiptStatus::Retry, {}} &&
		!Actions.Result(0) && !Actions.Result(1));
	std::vector<InputAction> Executed;
	std::vector<FixedTickActionResult> Published;
	bool HooksPassed = true;
	const auto Execute = [&](u64 Tick, const InputAction& Action) {
		Executed.push_back(Action);
		const auto Pending = Actions.PeekSubmission();
		HooksPassed &= Actions.Stage({Actor, Epoch, Action}) == ActionReceipt{ActionReceiptStatus::Retry, {}} &&
			!Actions.Result(Action.Id) && (!Pending || Pending->Result.Id != Action.Id) &&
			!Actions.RunNext([](u64, const InputAction&) { return ActionDecision{true, 0, {}}; });
		return Tick == 1 ? ActionDecision{true, 0, 153} : ActionDecision{false, 9, 154};
	};
	const auto Update = Map.TickFixedPhases(40ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			HooksPassed &= Actions.RunNext(Execute) && !Actions.RunNext(Execute) &&
				!Actions.Result(static_cast<u32>(Context.Tick - 1));
			Actions.PublishResults(Context.Tick, [&](FixedTickActionResult) { HooksPassed = false; });
		}
		return true;
	}, [&](u64 Tick) {
		Actions.PublishResults(Tick, [&](FixedTickActionResult Result) { Published.push_back(Result); });
		HooksPassed &= !Actions.RunNext(Execute);
	});
	const FixedTickActionResult Accepted{0, 1, ActionOutcome::Accepted, 0, 153};
	const FixedTickActionResult Rejected{1, 2, ActionOutcome::Rejected, 9, {}};
	Passed &= Expect("one action per tick resolves in serial order and publishes only after clock commit",
		Update == FixedStepClock::Update{2, 2, 0ns, 0ns} && HooksPassed && Executed == std::vector<InputAction>{Shot.Action, Reload.Action} &&
		Published == std::vector<FixedTickActionResult>{Accepted, Rejected});
	Passed &= Expect("retry after lost publication returns the exact committed outcome for each action",
		Actions.Stage(Shot) == ActionReceipt{ActionReceiptStatus::Retry, Accepted} &&
		Actions.Stage(Edge(0, InputActionKind::Jump)) == ActionReceipt{ActionReceiptStatus::Retry, Accepted} &&
		Actions.Stage(Reload) == ActionReceipt{ActionReceiptStatus::Retry, Rejected});
	const auto Idle = Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			HooksPassed &= !Actions.RunNext(Execute);
		}
		return true;
	}, [](u64) {});
	std::vector<FixedTickActionResult> Republished;
	Actions.PublishResults(1, [&](FixedTickActionResult Result) { Republished.push_back(Result); });
	Passed &= Expect("a retained result can be published again without executing the action again",
		Idle == FixedStepClock::Update{1, 3, 0ns, 0ns} && HooksPassed && Executed.size() == 2 &&
		Republished == std::vector<FixedTickActionResult>{Accepted});
	return Passed;
}

bool CheckExpiry()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	FixedTickPlayerActions Actions(Map, Actor, Epoch, 2);
	bool Passed = Expect("several one-shot actions can wait independently of their originating commands",
		Actions.Stage(Edge(1)).Status == ActionReceiptStatus::Queued &&
		Actions.Stage(Edge(0)).Status == ActionReceiptStatus::Queued &&
		Actions.Stage(Edge(2)).Status == ActionReceiptStatus::Queued);
	std::vector<u32> Executed;
	std::vector<FixedTickActionResult> Published;
	const auto Execute = [&](u64, const InputAction& Action) {
		Executed.push_back(Action.Id);
		return ActionDecision{true, 0, {}};
	};
	const auto Publish = [&](u64 Tick) {
		Actions.PublishResults(Tick, [&](FixedTickActionResult Result) { Published.push_back(Result); });
	};
	const auto Deferred = Map.TickFixedPhases(20ms, [](TickPhaseContext) { return false; }, Publish);
	Passed &= Expect("a deferred boundary spends no action lifetime or budget",
		Deferred == FixedStepClock::Update{0, 0, 20ms, 0ns} && !Actions.RunNext(Execute) && Published.empty());
	(void)Map.TickFixedPhases(0ns, [](TickPhaseContext) { return true; }, Publish);
	(void)Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			(void)Actions.RunNext(Execute);
		}
		return true;
	}, Publish);
	Passed &= Expect("an action can run at the inclusive lifetime limit",
		Executed == std::vector<u32>{0} && Actions.Result(0) == FixedTickActionResult{0, 2, ActionOutcome::Accepted, 0, {}});
	const auto Retry = Actions.Stage(Edge(1));
	(void)Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			(void)Actions.RunNext(Execute);
		}
		return true;
	}, Publish);
	const FixedTickActionResult ExpiredFirst{1, 3, ActionOutcome::Expired, 0, {}};
	const FixedTickActionResult ExpiredSecond{2, 3, ActionOutcome::Expired, 0, {}};
	Passed &= Expect("retry does not renew the lifetime and expired actions publish a result without reaching the executor",
		Retry == ActionReceipt{ActionReceiptStatus::Retry, {}} && Executed == std::vector<u32>{0} &&
		Published == std::vector<FixedTickActionResult>{{0, 2, ActionOutcome::Accepted, 0, {}}, ExpiredFirst, ExpiredSecond} &&
		Actions.Stage(Edge(1)) == ActionReceipt{ActionReceiptStatus::Retry, ExpiredFirst});
	return Passed;
}

bool CheckScopeAndReordering()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	constexpr u32 Floor = u32(-2);
	FixedTickPlayerActions Actions(Map, Actor, Epoch, 8, Floor);
	FixedTickPlayerActions Other(Map, OtherActor, Epoch, 8, Floor);
	auto WrongEpoch = Edge(Floor);
	++WrongEpoch.ConnectionEpoch;
	auto WrongLease = Edge(Floor);
	++WrongLease.Actor.LeaseGeneration;
	auto WrongLife = Edge(Floor);
	++WrongLife.Actor.Body.LifeId;
	bool Passed = Expect("epoch, lease, life and payload validation precede action receipt",
		Other.Stage(Edge(Floor)).Status == ActionReceiptStatus::Invalid &&
		Actions.Stage(WrongEpoch).Status == ActionReceiptStatus::Invalid && Actions.Stage(WrongLease).Status == ActionReceiptStatus::Invalid &&
		Actions.Stage(WrongLife).Status == ActionReceiptStatus::Invalid &&
		Actions.Stage(Edge(Floor, InputActionKind::Equip, 32)).Status == ActionReceiptStatus::Invalid);
	Passed &= Expect("the action window retains reorder gaps across wrap and admits exactly 64 serials",
		Actions.Stage(Edge(0)).Status == ActionReceiptStatus::Queued && Actions.Stage(Edge(Floor)).Status == ActionReceiptStatus::Queued &&
		Actions.Stage(Edge(61)).Status == ActionReceiptStatus::Queued && Actions.Stage(Edge(62)).Status == ActionReceiptStatus::OutsideWindow &&
		Actions.Stage(Edge(Floor - 1)).Status == ActionReceiptStatus::OutsideWindow &&
		Other.Stage({OtherActor, Epoch, Edge(Floor).Action}).Status == ActionReceiptStatus::Queued);
	std::vector<u32> Executed;
	(void)Map.TickFixedPhases(40ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Prepare)
		{
			(void)Actions.RunNext([&](u64, const InputAction& Action) {
				Executed.push_back(Action.Id);
				return ActionDecision{true, 0, {}};
			});
			(void)Other.RunNext([](u64, const InputAction&) { return ActionDecision{false, 31, {}}; });
		}
		return true;
	}, [](u64) {});
	Passed &= Expect("missing serials do not stall later actions and two actors can resolve the same serial independently",
		Executed == std::vector<u32>{Floor, 0} && Actions.Result(Floor) == FixedTickActionResult{Floor, 1, ActionOutcome::Accepted, 0, {}} &&
		Other.Result(Floor) == FixedTickActionResult{Floor, 1, ActionOutcome::Rejected, 31, {}});
	const bool LateGap = Actions.Stage(Edge(u32(-1))).Status == ActionReceiptStatus::Queued;
	(void)Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Prepare)
		{
			(void)Actions.RunNext([&](u64, const InputAction& Action) {
				Executed.push_back(Action.Id);
				return ActionDecision{true, 0, {}};
			});
		}
		return true;
	}, [](u64) {});
	Passed &= Expect("a previously missing serial can arrive behind a committed higher serial",
		LateGap && Executed == std::vector<u32>{Floor, 0, u32(-1)} &&
		Actions.Result(u32(-1)) == FixedTickActionResult{u32(-1), 3, ActionOutcome::Accepted, 0, {}});

	return Passed;
}

bool CheckFullWindow()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	FixedTickPlayerActions Actions(Map, Actor, Epoch, 1);
	bool Queued = true;
	for (u32 Id = 0; Id < 64; ++Id)
	{
		Queued &= Actions.Stage(Edge(Id)).Status == ActionReceiptStatus::Queued;
	}
	bool Passed = Expect("a full window keeps pending work and rejects the next serial",
		Queued && Actions.Stage(Edge(64)).Status == ActionReceiptStatus::OutsideWindow);
	std::vector<FixedTickActionResult> Published;
	int Executed = 0;
	const auto Update = Map.TickFixedPhases(400ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			(void)Actions.RunNext([&](u64, const InputAction&) {
				++Executed;
				return ActionDecision{true, 0, {}};
			});
		}
		return true;
	}, [&](u64 Tick) {
		Actions.PublishResults(Tick, [&](FixedTickActionResult Result) { Published.push_back(Result); });
	});
	bool InOrder = Published.size() == 64;
	for (u32 Id = 1; InOrder && Id < 64; ++Id)
	{
		InOrder = Published[Id] == FixedTickActionResult{Id, 2, ActionOutcome::Expired, 0, {}};
	}
	Passed &= Expect("catch-up executes one fresh action and reports every expiry once at its simulated tick",
		Update == FixedStepClock::Update{4, 4, 80ms, 240ms} && Executed == 1 && InOrder &&
		Published.front() == FixedTickActionResult{0, 1, ActionOutcome::Accepted, 0, {}});
	Passed &= Expect("full delivery confirms each cached outcome while retries are still in grace",
		ConfirmSubmittedResults(Actions, 64) && Actions.Result(0) && Actions.Result(63) &&
		Actions.Stage(Edge(64)).Status == ActionReceiptStatus::OutsideWindow);
	ServiceThrough(Map, Actions, 7);
	Passed &= Expect("the worker reuses the full window without replaying expired or executed serials",
		!Actions.Result(0) && !Actions.Result(63) && Actions.Stage(Edge(63)).Status == ActionReceiptStatus::OutsideWindow &&
		Actions.Stage(Edge(64)).Status == ActionReceiptStatus::Queued);
	return Passed;
}

bool CheckConfirmedRetirement()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	constexpr u32 Grace = 2;
	FixedTickPlayerActions Actions(Map, Actor, Epoch, Grace);
	if (Actions.Stage(Edge(0)).Status != ActionReceiptStatus::Queued ||
		Actions.Stage(Edge(2)).Status != ActionReceiptStatus::Queued)
	{
		return false;
	}
	ServiceThrough(Map, Actions, 8);
	const auto First = Actions.PeekSubmission();
	if (!Expect("elapsed ticks alone leave the undelivered outcome and full serial range intact",
		First && First->Result.Id == 0 && Actions.Result(2) &&
		Actions.Stage(Edge(64)).Status == ActionReceiptStatus::OutsideWindow))
	{
		return false;
	}
	if (!Expect("the exact original delivery starts the retry grace", Actions.ConfirmSubmission(*First)))
	{
		return false;
	}
	ServiceThrough(Map, Actions, 10);
	const auto Retry = Actions.Stage(Edge(0));
	const auto Second = Actions.PeekSubmission();
	if (!Expect("a retry through the grace boundary queues a resend behind the newer action",
		Retry == ActionReceipt{ActionReceiptStatus::Retry, First->Result} && Second && Second->Result.Id == 2))
	{
		return false;
	}
	ServiceThrough(Map, Actions, 12);
	if (!Actions.ConfirmSubmission(*Second))
	{
		return false;
	}
	const auto Resend = Actions.PeekSubmission();
	ServiceThrough(Map, Actions, 14);
	bool Passed = Expect("a pending resend blocks retirement after the original grace has elapsed",
		Resend && Resend->Result == First->Result && Resend->DemandId != First->DemandId &&
		Actions.PeekSubmission() == Resend && Actions.Result(0) == First->Result && Actions.Result(2) == Second->Result &&
		!Actions.ConfirmSubmission(*First) && Actions.Stage(Edge(64)).Status == ActionReceiptStatus::OutsideWindow);
	if (!Resend || !Actions.ConfirmSubmission(*Resend))
	{
		return false;
	}
	Passed &= Expect("a late retry cannot extend the grace of a confirmed resend",
		Actions.Stage(Edge(0)) == Retry && !Actions.PeekSubmission());
	ServiceThrough(Map, Actions, 15);
	Passed &= Expect("a tick releases only the eligible prefix while the later outcome is still in grace",
		!Actions.Result(0) && Actions.Result(2) == Second->Result &&
		Actions.Stage(Edge(65)).Status == ActionReceiptStatus::OutsideWindow);
	ServiceThrough(Map, Actions, 16);
	Passed &= Expect("only the worker tick retires the eligible prefix and reopens the window",
		!Actions.Result(0) && !Actions.Result(2) && Actions.Stage(Edge(0)).Status == ActionReceiptStatus::OutsideWindow &&
		Actions.Stage(Edge(1)).Status == ActionReceiptStatus::OutsideWindow &&
		Actions.Stage(Edge(66)).Status == ActionReceiptStatus::Queued &&
		Actions.Stage(Edge(67)).Status == ActionReceiptStatus::OutsideWindow);
	return Passed;
}

bool CheckRetirementAcrossWrap()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	constexpr u32 Floor = u32(-2);
	FixedTickPlayerActions Actions(Map, Actor, Epoch, 1, Floor);
	if (Actions.Stage(Edge(0)).Status != ActionReceiptStatus::Queued)
	{
		return false;
	}
	ServiceThrough(Map, Actions, 1);
	if (Actions.Stage(Edge(Floor)).Status != ActionReceiptStatus::Queued)
	{
		return false;
	}
	ServiceThrough(Map, Actions, 2);
	const auto Higher = Actions.PeekSubmission();
	if (!Expect("a later serial can be confirmed while a reordered lower result is pending",
		Higher && Higher->Result.Id == 0 && Actions.ConfirmSubmission(*Higher)))
	{
		return false;
	}
	ServiceThrough(Map, Actions, 6);
	const auto Lower = Actions.PeekSubmission();
	bool Passed = Expect("a confirmed higher serial stays cached behind an older unconfirmed result",
		Lower && Lower->Result.Id == Floor && Actions.Result(0) == Higher->Result &&
		Actions.Stage(Edge(62)).Status == ActionReceiptStatus::OutsideWindow);
	if (!Lower || !Actions.ConfirmSubmission(*Lower))
	{
		return false;
	}
	ServiceThrough(Map, Actions, 9);
	Passed &= Expect("retirement crosses wrap, closes observed gaps and preserves the unobserved suffix",
		!Actions.Result(Floor) && !Actions.Result(0) && Actions.Stage(Edge(u32(-1))).Status == ActionReceiptStatus::OutsideWindow &&
		Actions.Stage(Edge(1)).Status == ActionReceiptStatus::Queued &&
		Actions.Stage(Edge(64)).Status == ActionReceiptStatus::Queued && Actions.Stage(Edge(65)).Status == ActionReceiptStatus::OutsideWindow);
	return Passed;
}

bool CheckAbortedTick()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	FixedTickPlayerActions Actions(Map, Actor, Epoch, 8);
	const bool Staged = Actions.Stage(Edge(0)).Status == ActionReceiptStatus::Queued;
	int Executions = 0;
	int Publications = 0;
	bool ConfirmedEarly = false;
	const auto Result = Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			(void)Actions.RunNext([&](u64, const InputAction&) {
				++Executions;
				return ActionDecision{true, 0, {}};
			});
			ConfirmedEarly = Actions.ConfirmSubmission({Actor.Body, Epoch, 0, {0, Context.Tick, ActionOutcome::Accepted}});
		}
		return Context.Phase != TickPhase::ResolveAndCommit;
	}, [&](u64 Tick) {
		Actions.PublishResults(Tick, [&](FixedTickActionResult) { ++Publications; });
	});
	Actions.PublishResults(1, [&](FixedTickActionResult) { ++Publications; });
	return Expect("an executed action in an aborted tick cannot publish or retire as acknowledged",
		Staged && Result == FixedStepClock::Update{0, 0, 0ns, 0ns} && Executions == 1 &&
		Publications == 0 && !ConfirmedEarly && !Actions.Result(0) && !Actions.PeekSubmission());
}
}

bool Run()
{
	bool Passed = CheckRetryAndPublication();
	Passed &= CheckExpiry();
	Passed &= CheckScopeAndReordering();
	Passed &= CheckFullWindow();
	Passed &= CheckAbortedTick();
	Passed &= CheckConfirmedRetirement();
	Passed &= CheckRetirementAcrossWrap();
	return Passed;
}
}

