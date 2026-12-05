#include "../../../xrGame/Multiplayer/FixedTickPlayerActions.h"
#include "ActionResultSend.h"
#include "OutgoingTraffic.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace ActionResultDeliveryTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr JoinIdentity Peer{42, 1, 7};
constexpr Ipc::MapActor Actor{1, 2, {3, 4, 5}};
constexpr PlayerActionInput First{Actor, Peer.ConnectionEpoch, {0, 40, InputActionKind::FirePress, 0}};
constexpr PlayerActionInput Second{Actor, Peer.ConnectionEpoch, {1, 40, InputActionKind::Jump, 0}};

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

bool CheckWireFormat()
{
	using namespace Multiplayer::Wire;
	constexpr u8 Golden[]{
		0x49, 0x58, 0x4d, 0x50, 0x01, 0x00, 0x11, 0x00, 0x22, 0x00,
		0x2a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
		0x07, 0x00, 0x00, 0x00, 0x44, 0x33, 0x22, 0x11,
		0x03, 0x00, 0x04, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
		0xd4, 0xc3, 0xb2, 0xa1, 0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
		0x01, 0x34, 0x12, 0x01, 0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11,
	};
	constexpr PlayerActionResult Accepted{Peer, 0x11223344, Actor.Body,
		{0xa1b2c3d4, 0x0102030405060708ull, ActionOutcome::Accepted, 0x1234, 0x1112131415161718ull}};
	xr_array<u8, 64> Encoded{};
	bool Passed = Expect("action results match the bound golden datagram and use the reliable control class",
		EncodeActionResult(Accepted, Encoded) == sizeof(Golden) && std::ranges::equal(Encoded, Golden) &&
		DecodeActionResult(Golden) == Accepted && GetOutgoingTraffic(static_cast<MessageType>(0x11)) == OutgoingTraffic::Control);

	bool MalformedRejected = true;
	for (const std::size_t Offset : {10u, 32u, 36u, 52u, 55u})
	{
		auto Bytes = std::to_array(Golden);
		Bytes[Offset] = Offset == 52 || Offset == 55 ? 0x80 : 0;
		MalformedRejected &= !DecodeActionResult(Bytes);
	}
	auto MissingShotFlag = std::to_array(Golden);
	MissingShotFlag[55] = 0;
	auto RejectedWithShot = std::to_array(Golden);
	RejectedWithShot[52] = 2;
	Passed &= Expect("a decoder rejects malformed binding and outcome fields, noncanonical shots and truncated packets",
		MalformedRejected && !DecodeActionResult(MissingShotFlag) && !DecodeActionResult(RejectedWithShot) &&
		!DecodeActionResult(xr_span(Golden).first(63)));
	auto Invalid = Accepted;
	Invalid.Result.Tick = 0;
	Encoded.fill(0x5a);
	const auto Canary = Encoded;
	Passed &= Expect("encoding invalid or short output leaves caller bytes intact",
		!EncodeActionResult(Invalid, Encoded) && !EncodeActionResult(Accepted, xr_span(Encoded).first(63)) && Encoded == Canary);
	xr_array<u8, 65> Trailing{};
	std::ranges::copy(Golden, Trailing.begin());
	Trailing[8] = 35;
	auto ZeroShot = Accepted;
	ZeroShot.Result.ShotId = 0;
	Passed &= Expect("the explicit presence flag distinguishes a zero shot ID from no shot and the payload has a fixed length",
		!DecodeActionResult(Trailing) && EncodeActionResult(ZeroShot, Encoded) == 64 && DecodeActionResult(Encoded) == ZeroShot);
	return Passed;
}

bool ResolveActions(AuthoritativeMap& Map, FixedTickPlayerActions& Actions)
{
	if (!Map.Initialize([] { return true; }) || Actions.Stage(First).Status != ActionReceiptStatus::Queued ||
		Actions.Stage(Second).Status != ActionReceiptStatus::Queued)
	{
		return false;
	}
	bool Ran = true;
	const auto Update = Map.TickFixedPhases(40ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			Ran &= Actions.RunNext([](u64, const InputAction& Action) {
				return Action.Id == 0 ? ActionDecision{true, 0, 74} : ActionDecision{false, 13, {}};
			});
		}
		return true;
	}, [](u64) {});
	return Ran && Update == FixedStepClock::Update{2, 2, 0ns, 0ns};
}

void ServiceIdleTicks(AuthoritativeMap& Map, FixedTickPlayerActions& Actions, u32 Ticks)
{
	for (u32 Index = 0; Index < Ticks; ++Index)
	{
		(void)Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
			if (Context.Phase == TickPhase::Weapons)
			{
				(void)Actions.RunNext([](u64, const InputAction&) { return ActionDecision{false}; });
			}
			return true;
		}, [](u64) {});
	}
}

bool CheckBackpressureAndRetry()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	FixedTickPlayerActions Actions(Map, Actor, Peer.ConnectionEpoch, 8);
	if (!ResolveActions(Map, Actions))
	{
		return false;
	}
	ActionResultSend Delivery(Peer, Actor.Body, 50);
	xr_array<ReliableSendQueue::Slot, 1> Slots;
	ReliableSendQueue Control(Slots, 1, 50);
	constexpr u8 Preceding[]{0xaa};
	u32 Sequence = u32(-1);
	std::vector<xr_array<u8, 64>> Offers;
	bool Refuse = true;
	const auto Send = [&](xr_span<const u8> Bytes) noexcept {
		if (Bytes.size() != 64)
		{
			return ReliableSendAttempt::Failed;
		}
		xr_array<u8, 64> Copy;
		std::ranges::copy(Bytes, Copy.begin());
		Offers.push_back(Copy);
		return Refuse ? ReliableSendAttempt::Backpressured : ReliableSendAttempt::Accepted;
	};
	bool Passed = Expect("full application control traffic defers results without offering a frame, spending a sequence or releasing a result",
		Control.Enqueue(Preceding, 10) == ReliableEnqueueResult::Queued &&
		Delivery.SubmitNext(Actions, Control, Sequence, 10, Send) == ActionResultSendStatus::Deferred &&
		Control.Inspect(10).Failure == ReliableSendFailure::None && Offers.empty() && Sequence == u32(-1) && Actions.Result(0));
	Passed &= Expect("control drains first and native pressure retains the exact result for a retry",
		Control.SubmitNext(11, [](xr_span<const u8>) noexcept { return ReliableSendAttempt::Accepted; }) == ReliableSendResult::Submitted &&
		Delivery.SubmitNext(Actions, Control, Sequence, 12, Send) == ActionResultSendStatus::Deferred &&
		Offers.size() == 1 && Sequence == u32(-1) &&
		Actions.Stage(First).Result == FixedTickActionResult{0, 1, ActionOutcome::Accepted, 0, 74});
	const auto Pending = Actions.PeekSubmission();
	auto Altered = Pending;
	if (Altered)
	{
		++Altered->Result.Tick;
	}
	Passed &= Expect("only the exact pending outcome can be confirmed", Pending && Altered && !Actions.ConfirmSubmission(*Altered) &&
		Actions.PeekSubmission() == Pending);
	Refuse = false;
	Passed &= Expect("an accepted attempt sends the same bytes and only then advances the wire sequence",
		Delivery.SubmitNext(Actions, Control, Sequence, 13, Send) == ActionResultSendStatus::Submitted &&
		Offers.size() == 2 && Offers[0] == Offers[1] && Sequence == 0 &&
		Wire::DecodeActionResult(Offers[1]) == Wire::PlayerActionResult{Peer, u32(-1), Actor.Body, {0, 1, ActionOutcome::Accepted, 0, 74}});
	const auto Replay = Actions.Stage(First);
	const auto RepeatedReplay = Actions.Stage(First);
	Passed &= Expect("a replay rearms one retained result and stays behind the already pending result",
		Replay == ActionReceipt{ActionReceiptStatus::Retry, FixedTickActionResult{0, 1, ActionOutcome::Accepted, 0, 74}} &&
		RepeatedReplay == Replay &&
		Delivery.SubmitNext(Actions, Control, Sequence, 14, Send) == ActionResultSendStatus::Submitted &&
		Offers.size() == 3 &&
		Wire::DecodeActionResult(Offers[2]) == Wire::PlayerActionResult{Peer, 0, Actor.Body, {1, 2, ActionOutcome::Rejected, 13, {}}});
	const auto Rearmed = Actions.PeekSubmission();
	Passed &= Expect("a confirmation from an earlier demand cannot release the rearmed result",
		Pending && Rearmed && Rearmed->Result == Replay.Result && Rearmed->DemandId != Pending->DemandId &&
		!Actions.ConfirmSubmission(*Pending) && Actions.PeekSubmission() == Rearmed);
	Passed &= Expect("the rearmed result is submitted exactly once with the next message sequence",
		Delivery.SubmitNext(Actions, Control, Sequence, 15, Send) == ActionResultSendStatus::Submitted &&
		Delivery.SubmitNext(Actions, Control, Sequence, 16, Send) == ActionResultSendStatus::Idle && Sequence == 2 &&
		Offers.size() == 4 && Replay.Result &&
		Wire::DecodeActionResult(Offers[3]) == Wire::PlayerActionResult{Peer, 1, Actor.Body, *Replay.Result});
	ServiceIdleTicks(Map, Actions, 10);
	Passed &= Expect("worker ticks retire submitted results and reject retired retries",
		!Actions.Result(0) && !Actions.Result(1) && Actions.Stage(First).Status == ActionReceiptStatus::OutsideWindow);
	return Passed;
}

bool CheckExpiryAfterCommit()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	FixedTickPlayerActions Actions(Map, Actor, Peer.ConnectionEpoch, 0);
	if (!Map.Initialize([] { return true; }) || Actions.Stage(First).Status != ActionReceiptStatus::Queued)
	{
		return false;
	}
	ActionResultSend Delivery(Peer, Actor.Body, 5);
	xr_array<ReliableSendQueue::Slot, 1> Slots;
	ReliableSendQueue Control(Slots, 1, 10);
	u32 Sequence = 1;
	int Executions = 0;
	int Offers = 0;
	bool Hidden = false;
	bool Published = false;
	const auto Send = [&](xr_span<const u8> Bytes) noexcept {
		++Offers;
		Published = Wire::DecodeActionResult(Bytes) == Wire::PlayerActionResult{Peer, 1, Actor.Body, {0, 1, ActionOutcome::Expired, 0, {}}};
		return ReliableSendAttempt::Accepted;
	};
	const auto Update = Map.TickFixedPhases(20ms, [&](TickPhaseContext Context) {
		if (Context.Phase == TickPhase::Weapons)
		{
			(void)Actions.RunNext([&](u64, const InputAction&) {
				++Executions;
				return ActionDecision{true, 0, {}};
			});
			Hidden = Delivery.SubmitNext(Actions, Control, Sequence, 10, Send) == ActionResultSendStatus::Idle && Sequence == 1;
		}
		return true;
	}, [&](u64) { (void)Delivery.SubmitNext(Actions, Control, Sequence, 10, Send); });
	return Expect("expiry is sent from the committed tick and never runs as an action",
		Update == FixedStepClock::Update{1, 1, 0ns, 0ns} && Hidden && Published && Offers == 1 && Executions == 0 &&
		Sequence == 2 && !Actions.PeekSubmission());
}

bool CheckFailuresRetainResults()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	FixedTickPlayerActions Actions(Map, Actor, Peer.ConnectionEpoch, 8);
	if (!ResolveActions(Map, Actions))
	{
		return false;
	}
	xr_array<ReliableSendQueue::Slot, 1> Slots;
	ReliableSendQueue Control(Slots, 1, 10);
	u32 Sequence = 41;
	int Attempts = 0;
	const auto Refuse = [&](xr_span<const u8>) noexcept {
		++Attempts;
		return ReliableSendAttempt::Backpressured;
	};
	ActionResultSend WrongBody(Peer, {3, 9, 5}, 5);
	bool Passed = Expect("a foreign result scope never offers bytes or consumes the producer head",
		WrongBody.SubmitNext(Actions, Control, Sequence, 99, Refuse) == ActionResultSendStatus::InvalidSource &&
		Attempts == 0 && Sequence == 41);
	const auto Pending = Actions.PeekSubmission();
	ActionResultSend Timed(Peer, Actor.Body, 5);
	Passed &= Expect("duplicate requests do not renew the head deadline under native pressure",
		Timed.SubmitNext(Actions, Control, Sequence, 100, Refuse) == ActionResultSendStatus::Deferred &&
		Actions.Stage(First).Result.has_value() &&
		Timed.SubmitNext(Actions, Control, Sequence, 104, Refuse) == ActionResultSendStatus::Deferred &&
		Timed.SubmitNext(Actions, Control, Sequence, 105, Refuse) == ActionResultSendStatus::TimedOut);
	Passed &= Expect("timed-out results stay retained and later calls preserve the terminal status",
		Timed.SubmitNext(Actions, Control, Sequence, 106, Refuse) == ActionResultSendStatus::TimedOut &&
		Attempts == 2 && Sequence == 41 && Actions.Result(0).has_value() && Actions.PeekSubmission() == Pending);
	ActionResultSend Failed(Peer, Actor.Body, 5);
	const auto Fail = [](xr_span<const u8>) noexcept { return ReliableSendAttempt::Failed; };
	Passed &= Expect("native terminal failure retains the source and disables later attempts",
		Failed.SubmitNext(Actions, Control, Sequence, 107, Fail) == ActionResultSendStatus::TransportFailed &&
		Failed.SubmitNext(Actions, Control, Sequence, 108, Refuse) == ActionResultSendStatus::TransportFailed &&
		Attempts == 2 && Sequence == 41 && Actions.PeekSubmission() == Pending);
	constexpr u8 Frame[]{0xee};
	ActionResultSend ControlFailed(Peer, Actor.Body, 5);
	Passed &= Expect("an already failed control FIFO stops result delivery with the producer head retained",
		Control.Enqueue(Frame, 109) == ReliableEnqueueResult::Queued && Control.Enqueue(Frame, 109) == ReliableEnqueueResult::CloseRequired &&
		ControlFailed.SubmitNext(Actions, Control, Sequence, 109, Refuse) == ActionResultSendStatus::ControlFailed &&
		Attempts == 2 && Sequence == 41 && Actions.PeekSubmission() == Pending);
	ServiceIdleTicks(Map, Actions, 12);
	Passed &= Expect("worker ticks keep a failed result pending past the action lifetime",
		Pending && Actions.PeekSubmission() == Pending && Actions.Result(0) == Pending->Result &&
		Actions.Stage(First).Status == ActionReceiptStatus::Retry);
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckWireFormat();
	Passed &= CheckBackpressureAndRetry();
	Passed &= CheckExpiryAfterCommit();
	Passed &= CheckFailuresRetainResults();
	return Passed;
}
}

