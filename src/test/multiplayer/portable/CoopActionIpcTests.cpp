#include "../../../xrGame/Multiplayer/FixedTickPlayerInput.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerPlayerFirearm.h"
#include "CoopWorkerEndpoint.h"

#include <algorithm>
#include <cstdio>

namespace CoopActionIpcTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;
using namespace std::chrono_literals;

constexpr WorldIdentity World{45, 1};
constexpr MapWorker Worker{0, 7};
constexpr MapActor Actor{2, 4, {6, 8, 1}};
constexpr u32 Epoch = 5;
constexpr WorkerFirearmBinding Weapon{Actor.Body, 11, 12};
constexpr MapActionInput Action{Actor, Epoch, {0, 911, InputActionKind::FirePress, 0}};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

class WorkerGameplay final : public IWorkerSurvivors, private IWorkerFirearmExecutor
{
public:
	bool Restore(const WorkerCommand&, xr_span<const u8>) noexcept override { return true; }
	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand&) noexcept override { return SnapshotPayload{1}; }
	std::optional<EntityRef> BodyFor(const WorkerCommand&) noexcept override { return Actor.Body; }
	std::optional<u32> CompletedGameplayTick() const noexcept override { return static_cast<u32>(Driver.CompletedTick()); }
	bool ApplyGameplay(const GameplayRequest& Request, GameplayReply& Reply) noexcept override
	{
		if (Request.Address.Operation == GameplayOperation::BindInput)
		{
			const auto ConnectionEpoch = Request.Address.ConnectionEpoch;
			if (!Movement || Movement->Epoch() != ConnectionEpoch)
			{
				Movement.emplace(Driver.Authority(), Actor, ConnectionEpoch);
				Firearm.emplace(Driver.Authority(), Actor, ConnectionEpoch, 8);
			}
			return true;
		}
		if (Request.Address.Operation == GameplayOperation::ReadActor)
		{
			Reply.Snapshot = ActorSnapshot{.Tick = *CompletedGameplayTick(),
				.LastAppliedInput = Movement ? Movement->LastApplied() : std::nullopt, .Alive = true};
			return true;
		}
		++StagedMovement;
		return Movement && Movement->Stage({Actor, Request.Address.ConnectionEpoch, Request.Input});
	}
	void StageAction(const MapActionInput& Input) noexcept override
	{
		++StagedActions;
		(void)Firearm->StageAction(Input);
	}
	std::optional<ActionResultSubmission> PeekActionResult(const MapActor&, u32 ConnectionEpoch) noexcept override
	{
		return Firearm->PeekSubmission(ConnectionEpoch);
	}
	void ConfirmActionResult(const MapActor&, const ActionResultSubmission& Receipt) noexcept override
	{
		Confirmed += Firearm->ConfirmSubmission(Receipt);
	}
	void Advance()
	{
		Now += 20ms;
		(void)Driver.Advance(Now, false, [](u64) { return true; }, [](u64) { return true; }, [&](u64) {
			Movement->PrepareMovement([&](const std::optional<UserCommand>&) { return CanApplyMovement; });
			return true;
		}, [](u64, u32) { return true; }, [&](u64 Tick) {
				return Firearm->BindWeapon(Weapon, *this) &&
					Firearm->CapturePose({Tick, Weapon, {1.f, 2.f, 3.f}, {0.f, 0.f, 1.f}});
			}, [&](u64) {
				Firearm->RunWeapons(Weapon, Movement->AppliedThisTick());
				return true;
			}, [](u64) { return true; }, [](u64) {});
	}

	bool CanApplyMovement = true;
	int StagedActions = 0;
	int StagedMovement = 0;
	int Confirmed = 0;
	int Executions = 0;

private:
	ActionDecision Advance(const WorkerFirearmStep& Step) noexcept override
	{
		if (Step.Intent.PressId)
		{
			++Executions;
			return {true, 0, 25};
		}
		return {true};
	}

	WorkerFixedTickDriver::TimePoint Now{};
	WorkerFixedTickDriver Driver{Now};
	std::optional<FixedTickPlayerInput> Movement;
	std::optional<WorkerPlayerFirearm> Firearm;
};

class Fixture
{
public:
	WorkerPoll Poll(xr_span<const u8> Header = {}, xr_span<const u8> Data = {}, std::size_t Fragment = FrameSize)
	{
		return Endpoint.Poll(5, [&](xr_span<u8> Output) {
			const auto Bytes = Offset < Header.size() ? Header.subspan(Offset) : Data.subspan(Offset - Header.size());
			const auto Count = std::min({Output.size(), Bytes.size(), Fragment});
			std::ranges::copy(Bytes.first(Count), Output.begin());
			Offset += Count;
			return Count ? PipeRead{PipeStatus::Data, Count} : PipeRead{PipeStatus::Idle};
		}, [&](const Frame& Reply, xr_span<const u8> Payload) {
			ReplyHeader = Reply;
			ReplyBytes.assign(Payload.begin(), Payload.end());
			return true;
		}, Backend);
	}

	WorkerPoll Send(const Frame& Header, xr_span<const u8> Body = {}, std::size_t Fragment = FrameSize)
	{
		Offset = 0;
		auto Status = Poll(Header, Body, Fragment);
		while (Status == WorkerPoll::Waiting && Offset < Header.size() + Body.size())
		{
			Status = Poll(Header, Body, Fragment);
		}
		Offset = 0;
		return Status;
	}

	bool Bind()
	{
		const WorkerCommand Activate{{World, Actor.Profile, Actor.Body.LifeId}, 0, WorkerOperation::Activate,
			{Worker, Actor.LeaseGeneration}, 0, 1};
		const u8 Snapshot[]{1};
		return Send(EncodeCommand(Activate, 1), Snapshot) == WorkerPoll::Replied && BindInput(Epoch);
	}

	bool BindInput(u32 ConnectionEpoch, bool Accepted = true)
	{
		const GameplayAddress Address{{World, Actor.Profile, Actor.Body.LifeId}, {Worker, Actor.LeaseGeneration},
			Actor.Body, ConnectionEpoch, 1, GameplayOperation::BindInput};
		return Send(EncodeGameplayRequest({Address})) == WorkerPoll::Replied &&
			DecodeGameplayReply(ReplyHeader, Address, ReplyBytes) == GameplayReply{Address, Accepted};
	}

	std::optional<MapGameplayReply> Complete(const MapGameplayRequest& Request)
	{
		if (Poll() != WorkerPoll::Waiting)
		{
			return {};
		}
		Backend.Advance();
		if (Poll() != WorkerPoll::Replied)
		{
			return {};
		}
		return DecodeMapGameplayReply(ReplyHeader, Request, ReplyBytes);
	}

	WorkerGameplay Backend;
	Frame ReplyHeader{};
	SnapshotPayload ReplyBytes;

private:
	WorkerEndpoint Endpoint{Worker};
	std::size_t Offset = 0;
};

bool CheckMovementAcknowledgement()
{
	Fixture Host;
	if (!Expect("bind a worker survivor before forwarding movement", Host.Bind()))
	{
		return false;
	}
	u32 RequestId = 2;
	const auto Exchange = [&](xr_span<const MapGameplayInput> Inputs) -> std::optional<MapGameplayCapture> {
		const MapGameplayKey Key{World, Worker, RequestId++};
		const auto Packet = EncodeMapGameplayRequest(Key, Inputs);
		if (!Packet || Host.Send(Packet->Header, Packet->Payload()) != WorkerPoll::Waiting)
		{
			return {};
		}
		const auto Reply = Host.Complete({Key, static_cast<u8>(Inputs.size())});
		return Reply ? Reply->Capture : std::nullopt;
	};

	constexpr MapGameplayInput Command{Actor, Epoch, {0, 17, 127, 0, 0, 0, 0}};
	Host.Backend.CanApplyMovement = false;
	const auto Skipped = Exchange({&Command, 1});
	bool Passed = Expect("IPC counts staged movement without acknowledging a command that the actor skipped",
		Skipped && Skipped->StagedInputs == 1 && Skipped->Count == 1 && Skipped->Tick == 1 &&
		!Skipped->Roster[0].State.LastAppliedInput);
	Host.Backend.CanApplyMovement = true;
	const auto Applied = Exchange({});
	Passed &= Expect("the next committed capture acknowledges applied command zero",
		Applied && Applied->Tick == 2 && Applied->StagedInputs == 0 && Applied->Roster[0].State.LastAppliedInput == 0);
	Passed &= Expect("same-epoch binding is idempotent", Host.BindInput(Epoch));
	const auto Repeated = Exchange({});
	Passed &= Expect("an idempotent bind preserves the applied serial",
		Repeated && Repeated->Roster[0].State.LastAppliedInput == 0);
	Passed &= Expect("the worker binds a new epoch", Host.BindInput(Epoch + 1));
	const auto OldEpoch = Exchange({&Command, 1});
	Passed &= Expect("a new epoch clears the prior command and ack and refuses old packets",
		OldEpoch && OldEpoch->StagedInputs == 0 && !OldEpoch->Roster[0].State.LastAppliedInput);
	auto NewCommand = Command;
	++NewCommand.ConnectionEpoch;
	const auto NewEpoch = Exchange({&NewCommand, 1});
	Passed &= Expect("the fresh epoch can apply and acknowledge its own command zero",
		NewEpoch && NewEpoch->StagedInputs == 1 && NewEpoch->Roster[0].State.LastAppliedInput == 0);
	return Passed;
}

bool CheckPayloadValidation()
{
	const MapGameplayKey Key{World, Worker, 8};
	const MapGameplayInput Movement{Actor, Epoch, {0, 0, 127, 0, 0, 0, 0}};
	const MapActionReceipt Receipt{Actor, Epoch, 0};
	const auto Packet = EncodeMapGameplayRequest(Key, {&Movement, 1}, {{&Action, 1}, {&Receipt, 1}});
	const auto Header = Packet ? DecodeMapGameplayRequest(Packet->Header) : std::nullopt;
	if (!Expect("a mixed request includes its receipt section", Header && Header->ReceiptCount == 1))
	{
		return false;
	}
	bool Passed = Expect("a request with truncated payload is rejected",
		!DecodeMapGameplayBatch(*Header, Packet->Payload().first(Packet->Size - 1)));
	auto Invalid = *Packet;
	// In the final receipt, zero the connection epoch immediately before the demand ID.
	std::ranges::fill(xr_span(Invalid.Bytes).subspan(Invalid.Size - sizeof(u64) - sizeof(u32), sizeof(u32)), 0);
	Fixture Host;
	Passed &= Expect("a malformed last record rejects the whole request before any staging",
		Host.Bind() && Host.Send(Invalid.Header, Invalid.Payload(), 11) == WorkerPoll::Failed &&
		Host.Backend.StagedMovement == 0 && Host.Backend.StagedActions == 0 && Host.Backend.Confirmed == 0);
	const MapActionReceipt RepeatedReceipts[]{Receipt, Receipt};
	const MapActionInput RepeatedActions[]{Action, Action};
	Passed &= Expect("each life can contribute unique actions and at most one receipt per batch",
		!EncodeMapGameplayRequest(Key, {}, {{}, RepeatedReceipts}) &&
		!EncodeMapGameplayRequest(Key, {}, {RepeatedActions, {}}));
	xr_array<MapActionInput, MaxInputActions + 1> TooMany;
	for (u32 Index = 0; Index < TooMany.size(); ++Index)
	{
		TooMany[Index] = Action;
		TooMany[Index].Action.Id = Index;
	}
	Passed &= Expect("an actor cannot use more than its action budget in one exchange",
		!EncodeMapGameplayRequest(Key, {}, {TooMany, {}}));

	const MapActor Other{3, 5, {9, 1, 1}};
	const ActionResultSubmission Head{Actor.Body, Epoch, 0, {0, 1, ActionOutcome::Rejected, 7}};
	const ActionResultSubmission OtherHead{Other.Body, Epoch, 11, {98, 1, ActionOutcome::Expired, 8}};
	MapGameplayReply Reply{Key, MapGameplayCapture{1, 0, 2}};
	Reply.Capture->Roster[0] = {Actor, {.Tick = 1, .Alive = true}, {}, Head};
	Reply.Capture->Roster[1] = {Other, {.Tick = 1, .Alive = true}, {}, OtherHead};
	auto ReplyPacket = EncodeMapGameplayReply(Reply);
	const auto Decoded = ReplyPacket ? DecodeMapGameplayReply(ReplyPacket->Header, *Header, ReplyPacket->Payload()) : std::nullopt;
	if (!Expect("multiple result heads are restored to their own roster entries",
		Decoded && Decoded->Capture && Decoded->Capture->Roster[0].ActionResult == Head &&
		Decoded->Capture->Roster[1].ActionResult == OtherHead))
	{
		return false;
	}
	// The first byte of each result record is its roster index.
	const auto ResultSize = (ReplyPacket->Size - 2 * MapActorSampleSize) / 2;
	ReplyPacket->Bytes[ReplyPacket->Size - ResultSize] = 0;
	Passed &= Expect("a reply cannot attach two results to the same roster actor",
		!DecodeMapGameplayReply(ReplyPacket->Header, *Header, ReplyPacket->Payload()));
	Reply.Capture->Roster[0].ActionResult = OtherHead;
	Passed &= Expect("a worker cannot encode a result under another body", !EncodeMapGameplayReply(Reply));
	return Passed;
}

bool CheckRebind()
{
	Fixture Host;
	if (!Expect("a newer connection can bind the same worker life and a stale bind is refused",
		Host.Bind() && Host.BindInput(Epoch + 1) && Host.BindInput(Epoch, false)))
	{
		return false;
	}
	const MapActionInput Actions[]{Action, {Actor, Epoch + 1, {1, 912, InputActionKind::Jump, 0}}};
	const MapGameplayKey Key{World, Worker, 8};
	const auto Packet = EncodeMapGameplayRequest(Key, {}, {Actions, {}});
	if (!Expect("only the new connection epoch can stage actions", Packet &&
		Host.Send(Packet->Header, Packet->Payload()) == WorkerPoll::Waiting && Host.Backend.StagedActions == 1))
	{
		return false;
	}
	const auto Result = Host.Complete({Key, 0, 2, 0});
	if (!Expect("the renewed binding owns the committed head", Result && Result->Capture &&
		Result->Capture->Roster[0].ActionResult &&
		Result->Capture->Roster[0].ActionResult->ConnectionEpoch == Epoch + 1 &&
		Result->Capture->Roster[0].ActionResult->Result.Id == Actions[1].Action.Id &&
		Result->Capture->Roster[0].ActionResult->Result.Outcome == ActionOutcome::Rejected && Host.Backend.Executions == 0))
	{
		return false;
	}
	const auto Head = Result->Capture->Roster[0].ActionResult;
	const MapActionReceipt StaleReceipt{Actor, Epoch, Head->DemandId};
	const MapGameplayKey ReceiptKey{World, Worker, 9};
	const auto Receipt = EncodeMapGameplayRequest(ReceiptKey, {}, {{}, {&StaleReceipt, 1}});
	if (!Expect("the prior epoch cannot confirm even the exact demand ID", Receipt &&
		Host.Send(Receipt->Header, Receipt->Payload()) == WorkerPoll::Waiting && Host.Backend.Confirmed == 0))
	{
		return false;
	}
	const auto Retained = Host.Complete({ReceiptKey, 0, 0, 1});
	return Expect("the current epoch keeps that demand", Retained && Retained->Capture &&
		Retained->Capture->Roster[0].ActionResult == Head);
}

bool CheckRoundTrip()
{
	Fixture Host;
	if (!Expect("bind a worker survivor before forwarding actions", Host.Bind()))
	{
		return false;
	}
	auto WrongEpoch = Action;
	++WrongEpoch.ConnectionEpoch;
	++WrongEpoch.Action.Id;
	auto WrongLease = Action;
	++WrongLease.Actor.LeaseGeneration;
	WrongLease.Action.Id = 2;
	const MapActionInput Actions[]{Action, WrongEpoch, WrongLease};
	const MapGameplayKey FirstKey{World, Worker, 2};
	const auto Packet = EncodeMapGameplayRequest(FirstKey, {}, {Actions, {}});
	const auto Header = Packet ? DecodeMapGameplayRequest(Packet->Header) : std::nullopt;
	const auto Decoded = Header ? DecodeMapGameplayBatch(*Header, Packet->Payload()) : std::nullopt;
	if (!Expect("an actions-only batch carries all typed records and its declared length",
		Header && Header->Key == FirstKey && Header->InputCount == 0 && Header->ActionCount == 3 && !Header->ReceiptCount &&
		MapGameplayRequestSize(*Header) == Packet->Payload().size() && Decoded &&
		std::ranges::equal(xr_span(Decoded->Actions).first(3), Actions)))
	{
		return false;
	}
	auto Foreign = FirstKey;
	++Foreign.Worker.Incarnation;
	const auto ForeignPacket = EncodeMapGameplayRequest(Foreign, {}, {Actions, {}});
	bool Passed = Expect("a foreign worker incarnation cannot stage an action",
		ForeignPacket && Host.Send(ForeignPacket->Header, ForeignPacket->Payload()) == WorkerPoll::Replied &&
		Host.Backend.StagedActions == 0);
	Passed &= Expect("the worker stages only the exact live lease and input epoch and waits for a new tick",
		Host.Send(Packet->Header, Packet->Payload(), 11) == WorkerPoll::Waiting && Host.Backend.StagedActions == 1 &&
		Host.Backend.Executions == 0);
	const auto First = Host.Complete(*Header);
	const ActionResultSubmission Accepted{Actor.Body, Epoch, 0, {0, 1, ActionOutcome::Accepted, 0, 25}};
	Passed &= Expect("the result crosses in the completed actor capture",
		First && First->Capture && First->Capture->Actors().size() == 1 &&
		First->Capture->Roster[0].ActionResult == Accepted && Host.Backend.Executions == 1);

	const MapActionReceipt Receipt{Actor, Epoch, Accepted.DemandId};
	const MapGameplayKey RetryKey{World, Worker, 3};
	const auto Retry = EncodeMapGameplayRequest(RetryKey, {}, {{&Action, 1}, {&Receipt, 1}});
	Passed &= Expect("a receipt is applied before a retry in the same request",
		Retry && Host.Send(Retry->Header, Retry->Payload()) == WorkerPoll::Waiting && Host.Backend.Confirmed == 1);
	const auto Replayed = Host.Complete({RetryKey, 0, 1, 1});
	auto Next = Accepted;
	++Next.DemandId;
	Passed &= Expect("the retry offers a new demand for the original result without running the action again",
		Replayed && Replayed->Capture && Replayed->Capture->Roster[0].ActionResult == Next && Host.Backend.Executions == 1);

	const MapGameplayKey StaleKey{World, Worker, 4};
	const auto Stale = EncodeMapGameplayRequest(StaleKey, {}, {{}, {&Receipt, 1}});
	Passed &= Expect("an old receipt cannot consume the newer demand",
		Stale && Host.Send(Stale->Header, Stale->Payload()) == WorkerPoll::Waiting && Host.Backend.Confirmed == 1);
	const auto Retained = Host.Complete({StaleKey, 0, 0, 1});
	Passed &= Expect("without the exact receipt the next capture repeats the same demand",
		Retained && Retained->Capture && Retained->Capture->Roster[0].ActionResult == Next);
	const MapActionReceipt NextReceipt{Actor, Epoch, Next.DemandId};
	const MapGameplayKey FinishKey{World, Worker, 5};
	const auto Finish = EncodeMapGameplayRequest(FinishKey, {}, {{}, {&NextReceipt, 1}});
	Passed &= Expect("the exact new receipt reaches the worker",
		Finish && Host.Send(Finish->Header, Finish->Payload()) == WorkerPoll::Waiting && Host.Backend.Confirmed == 2);
	const auto Finished = Host.Complete({FinishKey, 0, 0, 1});
	Passed &= Expect("a consumed demand is absent from later captures",
		Finished && Finished->Capture && !Finished->Capture->Roster[0].ActionResult);
	return Passed;
}
bool CheckRetirementAfterReceipt()
{
	Fixture Host;
	if (!Host.Bind())
	{
		return false;
	}
	u32 RequestId = 20;
	const auto Exchange = [&](MapActionBatch Batch) -> std::optional<MapGameplayReply> {
		const auto Packet = EncodeMapGameplayRequest({World, Worker, RequestId++}, {}, Batch);
		const auto Request = Packet ? DecodeMapGameplayRequest(Packet->Header) : std::nullopt;
		if (!Request || Host.Send(Packet->Header, Packet->Payload()) != WorkerPoll::Waiting)
		{
			return {};
		}
		return Host.Complete(*Request);
	};
	const auto Head = [](const std::optional<MapGameplayReply>& Reply) -> std::optional<ActionResultSubmission> {
		return Reply && Reply->Capture && Reply->Capture->Count == 1 ? Reply->Capture->Roster[0].ActionResult : std::nullopt;
	};

	const auto First = Head(Exchange({{&Action, 1}, {}}));
	if (!First)
	{
		return false;
	}
	auto Next = Action;
	Next.Action.Id = InputSerialWindowSize;
	for (u32 Tick = 0; Tick < 10; ++Tick)
	{
		if (!Expect("without an IPC receipt the worker keeps the head and the next serial stays outside the window",
			Head(Exchange({{&Next, 1}, {}})) == First && Host.Backend.Executions == 1))
		{
			return false;
		}
	}
	const MapActionReceipt FirstReceipt{Actor, Epoch, First->DemandId};
	const auto Resend = Head(Exchange({{&Action, 1}, {&FirstReceipt, 1}}));
	if (!Expect("a same-batch retry during grace offers a new demand without running the action again",
		Resend && Resend->Result == First->Result && Resend->DemandId != First->DemandId && Host.Backend.Confirmed == 1))
	{
		return false;
	}
	for (u32 Tick = 0; Tick < 10; ++Tick)
	{
		if (!Expect("an earlier IPC receipt cannot release a pending resend",
			Head(Exchange({{&Next, 1}, {&FirstReceipt, 1}})) == Resend && Host.Backend.Executions == 1 && Host.Backend.Confirmed == 1))
		{
			return false;
		}
	}
	const MapActionReceipt FinalReceipt{Actor, Epoch, Resend->DemandId};
	const auto Released = Exchange({{}, {&FinalReceipt, 1}});
	if (!Expect("the exact resend receipt clears the pending head",
		Released && Released->Capture && !Head(Released) && Host.Backend.Confirmed == 2))
	{
		return false;
	}
	const MapActionInput Mixed[]{Action, Next};
	const auto NextHead = Head(Exchange({Mixed, {}}));
	return Expect("after retirement an IPC retry stays retired and the next serial can run",
		NextHead && NextHead->Result.Id == Next.Action.Id && Host.Backend.Executions == 2);
}

}

bool Run()
{
	const bool Validated = CheckPayloadValidation();
	const bool Rebound = CheckRebind();
	const bool Retired = CheckRetirementAfterReceipt();
	const bool Movement = CheckMovementAcknowledgement();
	return CheckRoundTrip() && Validated && Rebound && Retired && Movement;
}
}

