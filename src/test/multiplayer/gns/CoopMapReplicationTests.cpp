#include "CoopMapReplication.h"
#include "CatchUpDespawn.h"
#include "CombatantBarrier.h"
#include "ViewCueMessage.h"
#include "CoopHealthMessage.h"
#include "CoopConditionMessage.h"
#include "CoopEquipmentMessage.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <vector>

namespace CoopMapReplicationTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;

constexpr WorldIdentity World{421, 3};
constexpr MapWorker Worker{0, 7};
constexpr MapLease Lease{Worker, 2};
constexpr TransportPeer A{1, 21}, B{2, 22}, C{3, 23};
constexpr EntityRef First{12, 14, 1}, Second{13, 15, 1}, Third{14, 16, 1};

struct SentFrame
{
	TransportPeer Peer;
	Wire::MessageType Type;
	std::vector<u8> Bytes;
};

class Transport final : public IMapReplicationTransport
{
public:
	ReliableSendAttempt SendReliable(TransportPeer Peer, xr_span<const u8> Bytes) noexcept override
	{
		const auto Frame = Wire::DecodeEnvelope(Bytes);
		if (!Frame)
		{
			return ReliableSendAttempt::Failed;
		}
		if (Blocked && Blocked->first == Peer && Blocked->second == Frame->Header.Type)
		{
			return ReliableSendAttempt::Backpressured;
		}
		Frames.push_back({Peer, Frame->Header.Type, {Bytes.begin(), Bytes.end()}});
		return ReliableSendAttempt::Accepted;
	}

	SnapshotSendAttempt SendSnapshot(TransportPeer Peer, xr_span<const u8> Bytes) noexcept override
	{
		const auto Frame = Wire::DecodeEnvelope(Bytes);
		if (!Frame)
		{
			return SnapshotSendAttempt::Failed;
		}
		if (DropNext == std::pair(Peer, Frame->Header.Type))
		{
			DropNext.reset();
			return SnapshotSendAttempt::Dropped;
		}
		Frames.push_back({Peer, Frame->Header.Type, {Bytes.begin(), Bytes.end()}});
		return SnapshotSendAttempt::Accepted;
	}

	void ClosePeer(TransportPeer Peer) noexcept override { Closed.push_back(Peer); }

	std::size_t Count(TransportPeer Peer, Wire::MessageType Type) const
	{
		return std::ranges::count_if(Frames, [&](const SentFrame& Item) { return Item.Peer == Peer && Item.Type == Type; });
	}

	xr_span<const u8> Find(TransportPeer Peer, Wire::MessageType Type) const
	{
		const auto Frame = std::ranges::find_if(Frames, [&](const SentFrame& Item) { return Item.Peer == Peer && Item.Type == Type; });
		return Frame == Frames.end() ? xr_span<const u8>{} : xr_span<const u8>(Frame->Bytes);
	}

	std::optional<std::pair<TransportPeer, Wire::MessageType>> Blocked;
	std::optional<std::pair<TransportPeer, Wire::MessageType>> DropNext;
	std::vector<SentFrame> Frames;
	std::vector<TransportPeer> Closed;
};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

LanGrant Grant(TransportPeer Peer, u64 Profile)
{
	return {{World, Profile, 1}, Lease, static_cast<u32>(Peer.Generation), 8};
}

JoinIdentity Identity(TransportPeer Peer)
{
	return {World.ServerSession, World.WorldEpoch, static_cast<u32>(Peer.Generation)};
}

MapActorSample Sample(u64 Profile, EntityRef Body, u32 Tick, f32 X)
{
	return {{Profile, Lease.Generation, Body}, {.Tick = Tick, .Position = {X, 2, 3}, .Alive = true}};
}

MapGameplayReply Capture(u32 Tick, std::initializer_list<MapActorSample> Actors)
{
	MapGameplayReply Reply{{World, Worker, Tick}, MapGameplayCapture{Tick, 0, static_cast<u8>(Actors.size())}};
	std::ranges::copy(Actors, Reply.Capture->Roster.begin());
	return Reply;
}

class Fixture
{
public:
	void Pump()
	{
		for (u32 Frame = 0; Frame < 20; ++Frame)
		{
			Session.Pump(Network, ++Now);
		}
	}

	void Loaded(TransportPeer Peer)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Wire::EncodeClientMapLoaded({Identity(Peer), 1}, Bytes);
		Session.Receive(Peer, xr_span(Bytes).first(*Size), Now);
	}

	void Ready(TransportPeer Peer, JoinBarrier Barrier)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Wire::EncodeReadyAcknowledgement({Identity(Peer), 2, Barrier}, Bytes);
		Session.Receive(Peer, xr_span(Bytes).first(*Size), Now);
	}

	bool CompleteJoin(TransportPeer Peer)
	{
		const auto Barrier = Wire::DecodeServerJoinBarrier(Network.Find(Peer, Wire::MessageType::ServerJoinBarrier));
		if (!Barrier)
		{
			return false;
		}
		Ready(Peer, Barrier->Barrier);
		const auto Binding = Session.BeginInputBind(static_cast<u32>(Now));
		if (!Binding)
		{
			return false;
		}
		Session.CompleteInputBind({Binding->Address, true});
		Pump();
		return true;
	}

	void Input(TransportPeer Peer, JoinIdentity Source, EntityRef Body, u32 Sequence, s8 Forward = 127)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const UserCommand Command{Sequence, 0, Forward, 0, 0, 0, 0};
		const auto Size = Wire::EncodePlayerInput({Source, 3, Body}, xr_span(&Command, 1), {}, Bytes);
		Session.Receive(Peer, xr_span(Bytes).first(*Size), Now);
	}

	void Actions(TransportPeer Peer, JoinIdentity Source, EntityRef Body, xr_span<const InputAction> Actions)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Wire::EncodePlayerInput({Source, 3, Body}, {}, Actions, Bytes);
		Session.Receive(Peer, xr_span(Bytes).first(*Size), Now);
	}

	std::optional<CombatantBaseline> Baseline(TransportPeer Peer)
	{
		const auto Begin = Wire::DecodeBaselineBegin(Network.Find(Peer, Wire::MessageType::BaselineBegin));
		const auto End = Wire::DecodeBaselineEnd(Network.Find(Peer, Wire::MessageType::BaselineEnd));
		if (!Begin || !End || End->BaselineId != Begin->Manifest.BaselineId)
		{
			return {};
		}
		std::vector<u8> Bytes;
		for (const auto& Frame : Network.Frames)
		{
			if (Frame.Peer == Peer && Frame.Type == Wire::MessageType::BaselineChunk)
			{
				const auto Chunk = Wire::DecodeBaselineChunk(Frame.Bytes);
				if (!Chunk || Chunk->ChunkIndex * Wire::MaxBaselineChunkBytes != Bytes.size())
				{
					return {};
				}
				Bytes.insert(Bytes.end(), Chunk->Data.begin(), Chunk->Data.end());
			}
		}
		auto Baseline = CombatantBaseline::Decode({Begin->Identity, Begin->Manifest, Bytes}, Identity(Peer), Begin->Manifest.GetBoundary());
		return Baseline ? std::optional(*Baseline) : std::nullopt;
	}

	Transport Network;
	MapReplicationSession Session{World, Worker, "mp_source", "1.0"};
	u64 Now = 1;
};

bool CheckReplication()
{
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	xr_array<MapGameplayInput, MaxLanSurvivors> Movement;
	auto Unbound = Grant(A, 1);
	Unbound.ConnectionEpoch = 0;
	auto WrongWorker = Grant(A, 1);
	++WrongWorker.Lease.Worker.Incarnation;
	bool Passed = Expect("an assignment requires the correct worker, a map epoch and the current life",
		!Session.Admit(A, Unbound, First, Host.Now) && !Session.Admit(A, WrongWorker, First, Host.Now) &&
		!Session.Admit(A, Grant(A, 1), {First.ObjectId, First.Generation, 2}, Host.Now) &&
		Session.Admit(A, Grant(A, 1), First, Host.Now) &&
		!Session.Admit(A, Grant(B, 1), First, Host.Now) &&
		!Session.Admit(B, Grant(B, 1), First, Host.Now) && !Session.Admit(B, Grant(B, 2), First, Host.Now));
	Host.Pump();
	const auto Assignment = DecodeLanMapAssignment(Network.Find(A, Wire::MessageType::CoopMapAssignment));
	if (!Expect("playable assignment supplies map, version, connection epoch and live body",
		Assignment && Assignment->Peer() == Identity(A) && Assignment->Grant.Lease == Lease &&
		Assignment->Body == First && Assignment->MapName == "mp_source" && Assignment->MapVersion == "1.0"))
	{
		return false;
	}
	Host.Ready(A, {1, 1, 10, 0});
	Host.Input(A, Identity(A), First, 0);
	Passed &= Expect("early readiness and input cannot open the worker lane",
		!Session.BeginInputBind(91) && Session.TakeInputs(Movement) == 0);
	Host.Loaded(A);
	auto Wrong = Capture(8, {});
	++Wrong.Key.Worker.Incarnation;
	Passed &= Expect("worker incarnations are separate replication scopes", !Session.Publish(Wrong, Host.Now));
	Network.Blocked = std::pair(A, Wire::MessageType::CombatantBarrierChunk);
	Passed &= Expect("a worker capture starts the loaded peer's baseline",
		Session.Publish(Capture(9, {Sample(1, First, 9, 1)}), Host.Now));
	Host.Pump();
	const auto Barrier = Wire::DecodeServerJoinBarrier(Network.Find(A, Wire::MessageType::ServerJoinBarrier));
	const auto Baseline = Host.Baseline(A);
	if (!Expect("the first peer has a one-actor baseline and a barrier",
		Barrier && Baseline && Baseline->GetBoundary().CaptureTick == 9 && Baseline->GetRecords().size() == 1))
	{
		return false;
	}
	Host.Ready(A, Barrier->Barrier);
	Passed &= Expect("an acknowledgement cannot outrun the last barrier chunk", !Session.BeginInputBind(92));
	Network.Blocked.reset();
	Host.Pump();
	const auto Chunk = Wire::DecodeCombatantBarrierChunk(Network.Find(A, Wire::MessageType::CombatantBarrierChunk));
	Passed &= Expect("the barrier transfers its scoped roster", Chunk && Chunk->Barrier == Barrier->Barrier && Chunk->RecordCount == 1);
	auto Obsolete = Barrier->Barrier;
	++Obsolete.BarrierId;
	Host.Ready(A, Obsolete);
	Passed &= Expect("an obsolete acknowledgement cannot bind input", !Session.BeginInputBind(93));
	Host.Ready(A, Barrier->Barrier);
	const auto Binding = Session.BeginInputBind(94);
	if (!Expect("only the selected barrier schedules the worker bind",
		Binding && Binding->Address.Body == First && Binding->Address.ConnectionEpoch == A.Generation &&
		Binding->Address.Lease == Lease && !Session.BeginInputBind(95)))
	{
		return false;
	}
	Host.Input(A, Identity(A), First, 0);
	auto WrongBinding = Binding->Address;
	++WrongBinding.RequestId;
	Session.CompleteInputBind({WrongBinding, true});
	Host.Pump();
	Passed &= Expect("input waits for the matching worker bind",
		Session.TakeInputs(Movement) == 0 && Network.Find(A, Wire::MessageType::CoopControlReady).empty());
	Network.Blocked = std::pair(A, Wire::MessageType::CoopControlReady);
	Session.CompleteInputBind({Binding->Address, true});
	Passed &= Expect("the worker can complete a new capture before the readiness frame is delivered",
		Session.Publish(Capture(10, {Sample(1, First, 10, 1)}), Host.Now));
	Host.Pump();
	Host.Input(A, Identity(A), First, 0);
	Passed &= Expect("a backpressured readiness confirmation keeps input and live snapshots closed",
		Session.TakeInputs(Movement) == 0 && Network.Find(A, Wire::MessageType::SnapshotBatch).empty() &&
		!Session.CanTravel({1, Lease.Generation, First}));
	Network.Blocked.reset();
	Host.Pump();
	const auto Confirmed = DecodeCoopControlReady(Network.Find(A, Wire::MessageType::CoopControlReady));
	Passed &= Expect("only a ready actor under its exact lease can use a portal",
		Confirmed && Confirmed->Barrier == Barrier->Barrier && Session.CanTravel({1, Lease.Generation, First}) &&
		!Session.CanTravel({1, Lease.Generation + 1, First}) && !Session.CanTravel({1, Lease.Generation, Second}));
	Host.Ready(A, Barrier->Barrier);
	Host.Input(A, Identity(B), First, 0);
	Host.Input(A, Identity(A), Second, 0);
	Passed &= Expect("duplicate ready, wrong epoch and wrong body do not enter the input lane",
		!Session.BeginInputBind(96) && Session.TakeInputs(Movement) == 0);
	Host.Input(A, Identity(A), First, 0, 12);
	Host.Input(A, Identity(A), First, 0, 33);
	Host.Input(A, Identity(A), First, 1, 45);
	Passed &= Expect("one newest command is coalesced per actor with full worker scope",
		Session.TakeInputs(Movement) == 1 && Movement[0].Actor == MapActor{1, Lease.Generation, First} &&
		Movement[0].Command.Sequence == 1 && Movement[0].Command.Forward == 45 && Movement[0].ConnectionEpoch == A.Generation);

	Network.Frames.clear();
	Passed &= Expect("the second survivor can join while the first is ready", Session.Admit(B, Grant(B, 2), Second, Host.Now));
	Host.Loaded(B);
	Passed &= Expect("a new capture includes the first survivor's current pose",
		Session.Publish(Capture(11, {Sample(1, First, 11, 6), Sample(2, Second, 11, 8)}), Host.Now));
	Network.Blocked = std::pair(B, Wire::MessageType::BaselineEnd);
	Host.Pump();
	const auto Appeared = DecodeCatchUpSpawn(Network.Find(A, Wire::MessageType::CatchUpStateEvent));
	const auto Live = Wire::CombatantSnapshotBatch::Decode(Network.Find(A, Wire::MessageType::SnapshotBatch));
	Passed &= Expect("A sees B spawn and a live snapshot gated on that reliable event",
		Appeared && Wire::GetPublicCombatantState(Appeared->Snapshot).Body == Second && Appeared->Identity == Identity(A) && Live &&
		Live->GetHeader().RequiredEventWatermark == Appeared->StateEventSequence && Live->GetHeader().ServerTick == 11 &&
		Network.Find(B, Wire::MessageType::SnapshotBatch).empty() && Network.Find(A, Wire::MessageType::BaselineBegin).empty());
	Host.Input(A, Identity(A), First, 100);
	Passed &= Expect("B's stalled baseline and a long input gap leave A's input active",
		Session.TakeInputs(Movement) == 1 && Movement[0].Command.Sequence == 100);
	Passed &= Expect("the roster can change while B's baseline is in flight",
		Session.Publish(Capture(12, {Sample(1, First, 12, 7), Sample(2, Second, 12, 8), Sample(3, Third, 12, 9)}), Host.Now));
	Host.Pump();
	Passed &= Expect("B waits for its baseline before receiving roster events",
		Network.Find(B, Wire::MessageType::CatchUpStateEvent).empty());
	Network.Blocked.reset();
	Host.Pump();
	const auto Late = Host.Baseline(B);
	const auto Change = DecodeCatchUpSpawn(Network.Find(B, Wire::MessageType::CatchUpStateEvent));
	const auto LateBarrier = Wire::DecodeServerJoinBarrier(Network.Find(B, Wire::MessageType::ServerJoinBarrier));
	Passed &= Expect("B sees A's captured pose and then receives the intervening membership change",
		Late && Late->GetBoundary().CaptureTick == 11 && Late->GetRecords().size() == 2 &&
		Wire::GetPublicCombatantState(Late->GetRecords()[0]).Position[0] == 6 &&
		Change && Wire::GetPublicCombatantState(Change->Snapshot).Body == Third && LateBarrier &&
		LateBarrier->Barrier.EventWatermark == Change->StateEventSequence);
	if (!LateBarrier)
	{
		return false;
	}
	Host.Ready(B, LateBarrier->Barrier);
	const auto FailedBinding = Session.BeginInputBind(97);
	if (!Expect("B has its own bind", FailedBinding && FailedBinding->Address.Body == Second))
	{
		return false;
	}
	Session.CompleteInputBind({FailedBinding->Address, false});
	Host.Pump();
	Host.Input(B, Identity(B), Second, 0);
	Passed &= Expect("worker bind failure closes B without opening input",
		std::ranges::find(Network.Closed, B) != Network.Closed.end() && Session.TakeInputs(Movement) == 0);

	Network.Frames.clear();
	auto ChangedLease = Capture(13, {Sample(1, First, 13, 8), Sample(2, Second, 13, 8)});
	++ChangedLease.Capture->Roster[0].Actor.LeaseGeneration;
	Passed &= Expect("a new lease cannot reuse a published body generation", !Session.Publish(ChangedLease, Host.Now));
	Network.Blocked = std::pair(A, Wire::MessageType::CatchUpStateEvent);
	Passed &= Expect("the next worker roster can retire a body",
		Session.Publish(Capture(13, {Sample(1, First, 13, 8), Sample(2, Second, 13, 8)}), Host.Now));
	Host.Pump();
	Passed &= Expect("snapshots wait when transport backpressures the retirement record",
		Network.Find(A, Wire::MessageType::SnapshotBatch).empty());
	Network.Blocked.reset();
	Host.Pump();
	const auto Retired = Wire::DecodeCatchUpDespawn(Network.Find(A, Wire::MessageType::CatchUpStateEvent));
	const auto After = Wire::CombatantSnapshotBatch::Decode(Network.Find(A, Wire::MessageType::SnapshotBatch));
	Passed &= Expect("a reliable retire precedes the updated live roster",
		Retired && Retired->GetMessage().Body == Third && After && After->GetRecords().size() == 2 &&
		After->GetHeader().RequiredEventWatermark == Retired->GetMessage().StateEventSequence &&
		!Network.Frames.empty() && Network.Frames.front().Type == Wire::MessageType::CatchUpStateEvent);
	Session.Disconnect(A);
	Host.Input(A, Identity(A), First, 3);
	Passed &= Expect("late packets from disconnected peers cannot re-enter the session",
		Session.TakeInputs(Movement) == 0 && !Session.HasPeers());
	return Passed;
}

bool CheckActionRelay()
{
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	constexpr InputAction Press{4, 17, InputActionKind::FirePress, 0};
	constexpr InputAction Release{5, 17, InputActionKind::Jump, 0};
	const InputAction Bundle[]{Press, Release};
	xr_array<MapActionInput, MaxMapActions> Actions;
	xr_array<MapActionReceipt, MaxWorkerSurvivors> Receipts;
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now))
	{
		return false;
	}
	Host.Actions(A, Identity(A), First, Bundle);
	bool Passed = Expect("actions require completed worker input binding", Session.TakeActions(Actions) == 0);
	Host.Pump();
	Host.Loaded(A);
	if (!Session.Publish(Capture(9, {Sample(1, First, 9, 1)}), Host.Now))
	{
		return false;
	}
	Host.Pump();
	const auto Barrier = Wire::DecodeServerJoinBarrier(Network.Find(A, Wire::MessageType::ServerJoinBarrier));
	if (!Barrier)
	{
		return false;
	}
	Host.Ready(A, Barrier->Barrier);
	const auto Binding = Session.BeginInputBind(94);
	if (!Binding)
	{
		return false;
	}
	Session.CompleteInputBind({Binding->Address, true});
	Host.Pump();

	auto StaleIdentity = Identity(A);
	--StaleIdentity.ConnectionEpoch;
	Host.Actions(A, StaleIdentity, First, Bundle);
	Host.Actions(A, Identity(A), Second, Bundle);
	Passed &= Expect("actions from a stale epoch or another body are ignored", Session.TakeActions(Actions) == 0);
	Host.Actions(A, Identity(A), First, Bundle);
	const InputAction Conflicting[]{{Press.Id, Press.CommandSequence, InputActionKind::Reload, 0}, Release};
	Host.Actions(A, Identity(A), First, Conflicting);
	const MapActor Actor{1, Lease.Generation, First};
	const u32 Epoch = Identity(A).ConnectionEpoch;
	Passed &= Expect("actions-only input is scoped, ordered and coalesced until forwarded",
		Session.TakeActions(xr_span(Actions).first(1)) == 1 && Actions.front() == MapActionInput{Actor, Epoch, Press} &&
		Session.TakeActions(Actions) == 1 && Actions.front() == MapActionInput{Actor, Epoch, Release} &&
		Session.TakeActions(Actions) == 0);
	Host.Actions(A, Identity(A), First, Bundle);
	Passed &= Expect("the worker can see action retries after forwarding", Session.TakeActions(Actions) == 2);
	xr_array<InputAction, MaxInputActions> Full;
	for (u32 Index = 0; Index < Full.size(); ++Index)
	{
		Full[Index] = {20 + Index, 30, InputActionKind::Jump, 0};
	}
	const InputAction Extra{40, 30, InputActionKind::Jump, 0};
	Host.Actions(A, Identity(A), First, Full);
	Host.Actions(A, Identity(A), First, {&Extra, 1});
	Passed &= Expect("a full per-peer queue keeps the earlier actions",
		Session.TakeActions(Actions) == Full.size() &&
		std::ranges::equal(Full, xr_span(Actions).first(Full.size()), {}, std::identity{}, &MapActionInput::Action));
	Host.Actions(A, Identity(A), First, {&Extra, 1});
	Passed &= Expect("an overflowed action can use the next exchange after a retry",
		Session.TakeActions(Actions) == 1 && Actions.front().Action == Extra);

	ActionResultSubmission Head{First, Epoch, 0, {Press.Id, 10, ActionOutcome::Accepted, 0, 7}};
	auto Publish = [&](u32 Tick, std::optional<ActionResultSubmission> Result) {
		auto Pose = Sample(1, First, Tick, static_cast<f32>(Tick));
		Pose.ActionResult = Result;
		return Session.Publish(Capture(Tick, {Pose}), Host.Now);
	};
	auto StaleHead = Head;
	--StaleHead.ConnectionEpoch;
	Passed &= Publish(10, StaleHead);
	Host.Pump();
	Passed &= Expect("a result from an old input epoch is not delivered or receipted",
		Network.Find(A, Wire::MessageType::ActionResult).empty() && Session.ActionReceipts(Receipts) == 0);

	Network.Frames.clear();
	Network.Blocked = std::pair(A, Wire::MessageType::ActionResult);
	Passed &= Publish(11, Head);
	Host.Pump();
	Passed &= Publish(12, Head);
	Host.Pump();
	Passed &= Expect("result backpressure retains the worker head without holding up snapshots",
		Network.Find(A, Wire::MessageType::ActionResult).empty() &&
		!Network.Find(A, Wire::MessageType::SnapshotBatch).empty() && Session.ActionReceipts(Receipts) == 0);
	Network.Blocked.reset();
	Host.Pump();
	const auto Result = Wire::DecodeActionResult(Network.Find(A, Wire::MessageType::ActionResult));
	Passed &= Expect("reliable acceptance creates an exact worker receipt",
		Result && Result->Identity == Identity(A) && Result->Body == First && Result->Result == Head.Result &&
		Session.ActionReceipts(Receipts) == 1 && Receipts.front() == MapActionReceipt{Actor, Epoch, Head.DemandId});
	Network.Frames.clear();
	Passed &= Publish(13, Head);
	Host.Pump();
	Passed &= Expect("a repeated capture reoffers the receipt without sending a second reliable frame",
		Network.Find(A, Wire::MessageType::ActionResult).empty() && Session.ActionReceipts(Receipts) == 1);
	++Head.DemandId;
	Passed &= Publish(14, Head);
	Passed &= Expect("an old receipt is retired when the worker offers a new demand", Session.ActionReceipts(Receipts) == 0);
	Host.Pump();
	const auto Replayed = Wire::DecodeActionResult(Network.Find(A, Wire::MessageType::ActionResult));
	Passed &= Expect("a fresh demand can deliver the same committed outcome again",
		Replayed && Result && Replayed->MessageSequence > Result->MessageSequence && Replayed->Result == Head.Result &&
		Session.ActionReceipts(Receipts) == 1 && Receipts.front().DemandId == Head.DemandId);
	Passed &= Publish(15, std::nullopt);
	Passed &= Expect("an empty worker head completes the handoff", Session.ActionReceipts(Receipts) == 0);
	Session.Disconnect(A);
	Passed &= Expect("disconnect discards old action relay state",
		Session.TakeActions(Actions) == 0 && Session.ActionReceipts(Receipts) == 0);
	return Passed;
}

ViewCues Felt(std::initializer_list<const char*> Sections)
{
	ViewCues Cues;
	for (const char* Section : Sections)
	{
		(void)Cues.Record({*EffectorSection::Parse(Section), .5f});
	}
	return Cues;
}

bool CheckViewCueRelay()
{
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	auto Publish = [&](u32 Tick, ViewCues Own, ViewCues Other) {
		auto Pose = Sample(1, First, Tick, static_cast<f32>(Tick));
		auto Neighbour = Sample(2, Second, Tick, static_cast<f32>(Tick) + 5);
		Pose.Cues = Own;
		Neighbour.Cues = Other;
		return Session.Publish(Capture(Tick, {Pose, Neighbour}), Host.Now);
	};
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now) || !Session.Admit(B, Grant(B, 2), Second, Host.Now))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	if (!Publish(9, Felt({"joining"}), Felt({"other"})))
	{
		return false;
	}
	Host.Pump();
	const auto Barrier = Wire::DecodeServerJoinBarrier(Network.Find(A, Wire::MessageType::ServerJoinBarrier));
	if (!Barrier)
	{
		return false;
	}
	Host.Ready(A, Barrier->Barrier);
	const auto Binding = Session.BeginInputBind(95);
	if (!Binding)
	{
		return false;
	}
	Session.CompleteInputBind({Binding->Address, true});
	Host.Pump();
	bool Passed = Expect("cues felt before the survivor's client takes control are not sent",
		Network.Count(A, Wire::MessageType::ViewCues) == 0 && Network.Count(B, Wire::MessageType::ViewCues) == 0);

	Network.Frames.clear();
	Passed &= Publish(10, Felt({"a", "b"}), Felt({"other"}));
	Host.Pump();
	const auto Cues = Wire::DecodeViewCues(Network.Find(A, Wire::MessageType::ViewCues));
	Passed &= Expect("the owning client receives its own body's cues once",
		Network.Count(A, Wire::MessageType::ViewCues) == 1 && Cues && Cues->Identity == Identity(A) && Cues->Body == First &&
		Cues->Cues == Felt({"a", "b"}));
	Passed &= Expect("a survivor whose client is still joining gets no cues",
		Network.Count(B, Wire::MessageType::ViewCues) == 0);
	std::vector<u32> Sequences;
	for (const auto& Frame : Network.Frames)
	{
		if (Frame.Peer == A)
		{
			Sequences.push_back(Wire::DecodeEnvelope(Frame.Bytes)->Header.MessageSequence);
		}
	}
	Passed &= Expect("cues and snapshots share the peer's message sequence",
		Sequences.size() >= 2 && std::ranges::adjacent_find(Sequences, std::greater_equal{}) == Sequences.end());

	Network.Frames.clear();
	Passed &= Publish(11, Felt({"late"}), {});
	Host.Now += 200;
	Host.Pump();
	Passed &= Expect("cues older than the live snapshot age are discarded without closing the peer",
		Network.Count(A, Wire::MessageType::ViewCues) == 0 && Network.Closed.empty());
	Passed &= Publish(12, Felt({"fresh"}), {});
	Host.Pump();
	const auto Fresh = Wire::DecodeViewCues(Network.Find(A, Wire::MessageType::ViewCues));
	Passed &= Expect("discarded cues are not sent with later ones",
		Network.Count(A, Wire::MessageType::ViewCues) == 1 && Fresh && Fresh->Cues == Felt({"fresh"}));
	return Passed;
}

bool CheckOwnerHealthRelay()
{
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	using Wire::MessageType;
	const auto Publish = [&](u32 Tick, f32 HealthA, f32 HealthB) {
		auto Own = Sample(1, First, Tick, 1);
		auto Other = Sample(2, Second, Tick, 2);
		Own.State.Health = HealthA;
		Other.State.Health = HealthB;
		Own.State.Conditions = SurvivorConditions{HealthA, .125f, .25f, .5f};
		Other.State.Conditions = SurvivorConditions{HealthB, .25f, .5f, .75f};
		const bool Published = Session.Publish(Capture(Tick, {Own, Other}), Host.Now);
		Host.Pump();
		return Published;
	};
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now) || !Session.Admit(B, Grant(B, 2), Second, Host.Now))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	bool Passed = Expect("private health is held while a peer loads and confirms its baseline",
		Publish(9, .75f, .5f) && Network.Count(A, MessageType::CoopPlayerHealth) == 0 &&
		Network.Count(B, MessageType::CoopPlayerHealth) == 0 &&
		Network.Count(A, MessageType::CoopPlayerConditions) == 0 && Network.Count(B, MessageType::CoopPlayerConditions) == 0);
	if (!Host.CompleteJoin(A))
	{
		return false;
	}
	const auto Health = Wire::DecodeCoopPlayerHealth(Network.Find(A, MessageType::CoopPlayerHealth));
	Passed &= Expect("a ready peer receives only the matching owner's value even when another body exists in the same capture",
		Network.Count(A, MessageType::CoopPlayerHealth) == 1 && Network.Count(B, MessageType::CoopPlayerHealth) == 0 &&
		Health && Health->Identity == Identity(A) && Health->Body == First && Health->Tick == 9 && Health->Value == .75f);

	const auto Conditions = Wire::DecodeCoopPlayerConditions(Network.Find(A, MessageType::CoopPlayerConditions));
	Passed &= Expect("only the ready owner receives its private conditions, from the same tick as its health",
		Network.Count(A, MessageType::CoopPlayerConditions) == 1 && Network.Count(B, MessageType::CoopPlayerConditions) == 0 &&
		Health && Conditions && Conditions->Identity == Identity(A) && Conditions->Body == First && Conditions->Tick == Health->Tick &&
		Conditions->Value == SurvivorConditions{.75f, .125f, .25f, .5f});

	Network.DropNext = std::pair(A, MessageType::CoopPlayerHealth);
	Passed &= Expect("a lost health frame does not close the peer or back up its queue",
		Publish(10, .25f, .5f) && !Network.DropNext && Network.Closed.empty() &&
		Network.Count(A, MessageType::CoopPlayerHealth) == 1);
	Host.Loaded(B);
	if (!Publish(11, .25f, .5f) || !Host.CompleteJoin(B))
	{
		return false;
	}
	const auto LatestA = std::ranges::find_if(Network.Frames.rbegin(), Network.Frames.rend(),
		[&](const SentFrame& Frame) { return Frame.Peer == A && Frame.Type == MessageType::CoopPlayerHealth; });
	const auto HealthB = Wire::DecodeCoopPlayerHealth(Network.Find(B, MessageType::CoopPlayerHealth));
	Passed &= Expect("the next capture repeats unchanged health after a drop and the late peer receives only its own health",
		Network.Count(A, MessageType::CoopPlayerHealth) == 2 && LatestA != Network.Frames.rend() &&
		Wire::DecodeCoopPlayerHealth(LatestA->Bytes).transform([](const auto& Value) { return Value.Value; }) == .25f &&
		Network.Count(B, MessageType::CoopPlayerHealth) == 1 && HealthB && HealthB->Identity == Identity(B) &&
		HealthB->Body == Second && HealthB->Tick == 11 && HealthB->Value == .5f);

	const auto ConditionsB = Wire::DecodeCoopPlayerConditions(Network.Find(B, MessageType::CoopPlayerConditions));
	Passed &= Expect("a late join receives only its own condition values",
		Network.Count(B, MessageType::CoopPlayerConditions) == 1 && ConditionsB && ConditionsB->Identity == Identity(B) &&
		ConditionsB->Body == Second && ConditionsB->Tick == 11 &&
		ConditionsB->Value == SurvivorConditions{.5f, .25f, .5f, .75f});
	Network.Frames.clear();
	Network.DropNext = std::pair(A, MessageType::CoopPlayerConditions);
	Passed &= Expect("dropping a condition frame leaves the connection and the health lane active",
		Publish(12, .5f, .75f) && !Network.DropNext && Network.Closed.empty() &&
		Network.Count(A, MessageType::CoopPlayerHealth) == 1 && Network.Count(A, MessageType::CoopPlayerConditions) == 0);
	Passed &= Publish(13, .5f, .75f);
	const auto Recovered = Wire::DecodeCoopPlayerConditions(Network.Find(A, MessageType::CoopPlayerConditions));
	Passed &= Expect("the next capture repeats unchanged conditions after the drop",
		Network.Count(A, MessageType::CoopPlayerConditions) == 1 && Recovered && Recovered->Tick == 13 &&
		Recovered->Value == SurvivorConditions{.5f, .125f, .25f, .5f});
	return Passed;
}

bool CheckOwnerEquipmentRelay()
{
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	using Wire::MessageType;
	const SurvivorEquipment Rifle{3, EquippedFirearmState{30, 81, *EquipmentSection::Parse("wpn_ak74"), 20, 1, 61}};
	const SurvivorEquipment Pistol{2, EquippedFirearmState{38, 91, *EquipmentSection::Parse("wpn_pm"), 6, 0, 9}};
	const auto Publish = [&](u32 Tick, const SurvivorEquipment& FirstEquipment, bool Alive = true) {
		auto Own = Sample(1, First, Tick, 1);
		auto Other = Sample(2, Second, Tick, 2);
		Own.State.Equipment = FirstEquipment;
		Own.State.Alive = Alive;
		Own.State.WeaponProfileId = FirstEquipment.Firearm ? 2046944162u : 0;
		Other.State.Equipment = Pistol;
		Other.State.WeaponProfileId = 4052507450u;
		const bool Published = Session.Publish(Capture(Tick, {Own, Other}), Host.Now);
		Host.Pump();
		return Published;
	};
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now) || !Session.Admit(B, Grant(B, 2), Second, Host.Now))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	bool Passed = Expect("private gear waits for readiness",
		Publish(9, Rifle) && Network.Count(A, MessageType::CoopPlayerEquipment) == 0 &&
		Network.Count(B, MessageType::CoopPlayerEquipment) == 0);
	if (!Host.CompleteJoin(A))
	{
		return false;
	}
	const auto ReadyA = Wire::DecodeCoopPlayerEquipment(Network.Find(A, MessageType::CoopPlayerEquipment));
	Passed &= Expect("the ready owner receives one private sample from its own body on the barrier tick",
		Network.Count(A, MessageType::CoopPlayerEquipment) == 1 && Network.Count(B, MessageType::CoopPlayerEquipment) == 0 &&
		ReadyA && ReadyA->Identity == Identity(A) && ReadyA->Body == First && ReadyA->Tick == 9 && ReadyA->Value == Rifle);

	auto Depleted = Rifle;
	Depleted.Firearm->ReserveRounds = 0;
	Network.Frames.clear();
	Network.DropNext = std::pair(A, MessageType::CoopPlayerEquipment);
	Passed &= Expect("dropping a reserve-only update leaves both peers active",
		Publish(10, Depleted) && !Network.DropNext && Network.Closed.empty() && Network.Count(A, MessageType::CoopPlayerEquipment) == 0);
	Host.Loaded(B);
	if (!Publish(11, Depleted) || !Host.CompleteJoin(B))
	{
		return false;
	}
	const auto Repeated = Wire::DecodeCoopPlayerEquipment(Network.Find(A, MessageType::CoopPlayerEquipment));
	const auto ReadyB = Wire::DecodeCoopPlayerEquipment(Network.Find(B, MessageType::CoopPlayerEquipment));
	const auto Late = Host.Baseline(B);
	Passed &= Expect("the late peer's public baseline shows both equipped weapons",
		Late && Late->GetRecords().size() == 2 &&
		Wire::GetPublicCombatantState(Late->GetRecords()[0]).WeaponProfileId == 2046944162u &&
		Wire::GetPublicCombatantState(Late->GetRecords()[1]).WeaponProfileId == 4052507450u);
	Passed &= Expect("the next capture repeats the depleted reserve and the late owner receives their own count",
		Network.Count(A, MessageType::CoopPlayerEquipment) == 1 && Repeated && Repeated->Tick == 11 &&
		Repeated->Value == Depleted && Network.Count(B, MessageType::CoopPlayerEquipment) == 1 &&
		ReadyB && ReadyB->Identity == Identity(B) && ReadyB->Body == Second && ReadyB->Value == Pistol);

	Network.Frames.clear();
	const bool Published = Publish(12, {});
	const auto Holstered = Wire::DecodeCoopPlayerEquipment(Network.Find(A, MessageType::CoopPlayerEquipment));
	const auto OtherOwner = Wire::DecodeCoopPlayerEquipment(Network.Find(B, MessageType::CoopPlayerEquipment));
	Passed &= Expect("holstering clears the firearm and its counts only for that owner",
		Published && Holstered && Holstered->Value == SurvivorEquipment{} &&
		Network.Count(B, MessageType::CoopPlayerEquipment) == 1 && OtherOwner && OtherOwner->Value == Pistol);
	const auto HolsteredPublic = Wire::CombatantSnapshotBatch::Decode(Network.Find(B, MessageType::SnapshotBatch));
	Passed &= Expect("the observer clears a holstered weapon and retains their own profile",
		HolsteredPublic && HolsteredPublic->GetRecords().size() == 2 &&
		Wire::GetPublicCombatantState(HolsteredPublic->GetRecords()[0]).WeaponProfileId == 0 &&
		Wire::GetPublicCombatantState(HolsteredPublic->GetRecords()[1]).WeaponProfileId == 4052507450u);

	Network.Frames.clear();
	const bool PublishedDeath = Publish(13, Rifle, false);
	const auto Dead = Wire::CombatantSnapshotBatch::Decode(Network.Find(B, MessageType::SnapshotBatch));
	Passed &= Expect("a dead body's old equipment cannot reattach a public weapon",
		PublishedDeath && Dead && Dead->GetRecords().size() == 2 &&
		Wire::GetPublicCombatantState(Dead->GetRecords()[0]).WeaponProfileId == 0);

	Network.Frames.clear();
	auto VisualOnly = Sample(1, First, 14, 1);
	VisualOnly.State.WeaponProfileId = 2046944162u;
	const bool PublishedVisual = Session.Publish(Capture(14, {VisualOnly, Sample(2, Second, 14, 2)}), Host.Now);
	Host.Pump();
	const auto Attached = Wire::CombatantSnapshotBatch::Decode(Network.Find(B, MessageType::SnapshotBatch));
	Passed &= Expect("a weapon profile remains visible when the worker cannot report private ammunition",
		PublishedVisual && Attached && Attached->GetRecords().size() == 2 &&
		Wire::GetPublicCombatantState(Attached->GetRecords()[0]).WeaponProfileId == 2046944162u &&
		Network.Count(A, MessageType::CoopPlayerEquipment) == 0);
	return Passed;
}

bool CheckOwnerInventoryRelay()
{
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	using Wire::MessageType;
	if (!Expect("both inventory owners can enter the map",
		Session.Admit(A, Grant(A, 1), First, Host.Now) && Session.Admit(B, Grant(B, 2), Second, Host.Now)))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	bool Passed = Expect("inventory reads wait for owner control readiness",
		Session.Publish(Capture(9, {Sample(1, First, 9, 1), Sample(2, Second, 9, 2)}), Host.Now) &&
		!Session.BeginOwnerInventory(1, Host.Now));
	Host.Pump();
	if (!Expect("the first inventory owner becomes ready", Host.CompleteJoin(A)))
	{
		return false;
	}
	const auto Request = Session.BeginOwnerInventory(2, Host.Now);
	if (!Expect("only the ready owner is read", Request && Request->Address.Body == First))
	{
		return false;
	}
	const OwnerInventoryItems Items{{87, 12, *EquipmentSection::Parse("wpn_pm"), .5f, InventoryPlace::Slot, 2, true}};
	auto Wrong = Request->Address;
	++Wrong.Lease.Generation;
	Session.CompleteOwnerInventory({Wrong, true, {}, Items});
	Host.Pump();
	Passed &= Expect("a reply for another lease cannot publish addresses or item details",
		Network.Count(A, MessageType::CoopOwnerInventory) == 0 && Network.Count(B, MessageType::CoopOwnerInventory) == 0);

	Network.Blocked = std::pair(A, MessageType::CoopOwnerInventory);
	Session.CompleteOwnerInventory({Request->Address, true, {}, Items});
	Host.Pump();
	Passed &= Expect("backpressure retains the owner's page without closing the peer",
		Network.Count(A, MessageType::CoopOwnerInventory) == 0 && Network.Closed.empty());
	Network.Blocked.reset();
	Host.Pump();
	const auto Page = Wire::DecodeOwnerInventoryPage(Network.Find(A, MessageType::CoopOwnerInventory));
	Passed &= Expect("retry sends only the ready owner's addressed page",
		Page && Page->Body == First && Page->Identity == Identity(A) && Page->Total == 1 && Page->Records.front() == Items.front() &&
		Network.Count(A, MessageType::CoopOwnerInventory) == 1 && Network.Count(B, MessageType::CoopOwnerInventory) == 0);

	Host.Now += 100;
	const auto Again = Session.BeginOwnerInventory(3, Host.Now);
	if (!Expect("a ready owner can be polled again after the interval", Again.has_value()))
	{
		return false;
	}
	Session.CompleteOwnerInventory({Again->Address, true, {}, Items});
	Host.Pump();
	Passed &= Expect("unchanged inventory polls add no reliable pages", Network.Count(A, MessageType::CoopOwnerInventory) == 1);

	Host.Now += 100;
	const auto Changed = Session.BeginOwnerInventory(4, Host.Now);
	if (!Expect("another poll can detect changed owner inventory", Changed.has_value()))
	{
		return false;
	}
	Network.Frames.clear();
	Session.CompleteOwnerInventory({Changed->Address, true, {}, OwnerInventoryItems{}});
	Host.Pump();
	const auto Cleared = Wire::DecodeOwnerInventoryPage(Network.Find(A, MessageType::CoopOwnerInventory));
	Passed &= Expect("a changed empty pack clears the owner's previous contents",
		Cleared && Cleared->Revision == 4 && Cleared->Total == 0 && Network.Count(B, MessageType::CoopOwnerInventory) == 0);
	return Passed;
}

bool CheckMixedPublicRoster()
{
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	using Wire::MessageType;
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now) || !Session.Admit(B, Grant(B, 2), Second, Host.Now))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	const auto CapturePlayers = [&](u32 Tick) {
		return Capture(Tick, {Sample(1, First, Tick, 1), Sample(2, Second, Tick, 2)});
	};
	if (!Session.Publish(CapturePlayers(9), Host.Now))
	{
		return false;
	}
	Host.Pump();
	if (!Host.CompleteJoin(A))
	{
		return false;
	}

	constexpr EntityRef NpcBody{40, 4, 1};
	const Wire::StalkerCombatantSnapshot Npc{{.Participant = CoopNpcParticipant(NpcBody.ObjectId), .Body = NpcBody, .BodyProfileId = 7,
		.Position = {8.f, 2.f, 3.f}}, 9, {3, 21, 12}, {}, Wire::SnapshotRootMotion::Simulation, Wire::SnapshotTraversal::None, 0};
	const auto Mixed = [&](u32 Tick, const Wire::StalkerCombatantSnapshot& Stalker) {
		auto Reply = CapturePlayers(Tick);
		Reply.Capture->StalkerCount = 1;
		Reply.Capture->PublicStalkers.front() = Stalker;
		return Session.Publish(Reply, Host.Now);
	};
	Network.Frames.clear();
	if (!Mixed(10, Npc))
	{
		return false;
	}
	Host.Pump();
	const auto Spawned = DecodeCatchUpSpawn(Network.Find(A, MessageType::CatchUpStateEvent));
	const auto Live = Wire::CombatantSnapshotBatch::Decode(Network.Find(A, MessageType::SnapshotBatch));
	bool Passed = Expect("the ready peer receives the typed spawn before a live batch on its watermark",
		Spawned && Spawned->Snapshot == Wire::CombatantSnapshot(Npc) && Live &&
		Live->GetHeader().RequiredEventWatermark == Spawned->StateEventSequence && Live->GetRecords().size() == 3 &&
		Live->GetRecords().back() == Wire::CombatantSnapshot(Npc) &&
		Network.Count(A, MessageType::CoopPlayerEquipment) == 0);

	Host.Loaded(B);
	auto Moved = Npc;
	Moved.State.Position[0] = 12.f;
	if (!Mixed(11, Moved))
	{
		return false;
	}
	Host.Pump();
	const auto Late = Host.Baseline(B);
	Passed &= Expect("the late peer's public baseline includes the current stalker pose",
		Late && Late->GetRecords().size() == 3 && Late->GetRecords().back() == Wire::CombatantSnapshot(Moved));

	auto Conflict = Moved;
	Conflict.State.Participant = {1};
	Passed &= Expect("a stalker cannot claim the participant ID of a survivor", !Mixed(12, Conflict));
	Conflict = Moved;
	Conflict.State.Body.ObjectId = First.ObjectId;
	Passed &= Expect("a stalker cannot borrow a survivor's object number", !Mixed(12, Conflict));

	Network.Frames.clear();
	const bool RetiredCapture = Session.Publish(CapturePlayers(12), Host.Now);
	Host.Pump();
	const auto Retired = Wire::DecodeCatchUpDespawn(Network.Find(A, MessageType::CatchUpStateEvent));
	Passed &= Expect("removing the stalker publishes its lifetime retirement and keeps both clients connected",
		RetiredCapture && Retired && Retired->GetMessage().Body == NpcBody && Network.Closed.empty() && Session.HasPeers());
	return Passed;
}

Wire::StalkerCombatantSnapshot NpcAt(u16 Object, f32 X, u32 Generation = 1)
{
	return {{.Participant = CoopNpcParticipant(Object), .Body = {Object, Generation, Generation}, .BodyProfileId = 7,
		.Position = {X, 2.f, 3.f}}, 9};
}

MapGameplayReply CaptureNpcs(u32 Tick, xr_span<const Wire::StalkerCombatantSnapshot> Npcs, f32 PositionA = 0.f)
{
	auto Reply = Capture(Tick, {Sample(1, First, Tick, PositionA), Sample(2, Second, Tick, 1000.f)});
	Reply.Capture->StalkerCount = static_cast<u8>(Npcs.size());
	std::ranges::copy(Npcs, Reply.Capture->PublicStalkers.begin());
	return Reply;
}

Wire::MutantCombatantSnapshot MutantAt(u16 Object, f32 X, u32 Generation = 1)
{
	return {{.Participant = CoopNpcParticipant(Object), .Body = {Object, Generation, Generation}, .BodyProfileId = 19,
		.Position = {X, 2.f, 3.f}}, 32};
}

MapGameplayReply CaptureMixedNpcs(u32 Tick, xr_span<const Wire::StalkerCombatantSnapshot> Stalkers,
	xr_span<const Wire::MutantCombatantSnapshot> Mutants, f32 PositionA = 0.f)
{
	auto Reply = CaptureNpcs(Tick, Stalkers, PositionA);
	Reply.Capture->MutantCount = static_cast<u8>(Mutants.size());
	std::ranges::copy(Mutants, Reply.Capture->PublicMutants.begin());
	return Reply;
}

bool HasBody(const CombatantBaseline& Baseline, EntityRef Body)
{
	return std::ranges::any_of(Baseline.GetRecords(), [&](const auto& Record) {
		return Wire::GetPublicCombatantState(Record).Body == Body;
	});
}

bool CheckNpcPeerViews()
{
	using Wire::MessageType;
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now) || !Session.Admit(B, Grant(B, 2), Second, Host.Now))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	Host.Loaded(B);
	xr_array<Wire::StalkerCombatantSnapshot, 16> Npcs;
	for (u16 Index = 0; Index < Npcs.size(); ++Index)
	{
		Npcs[Index] = NpcAt(static_cast<u16>(40 + Index), static_cast<f32>(Index));
	}
	const xr_array Mutants{MutantAt(56, 1000.f)};
	if (!Expect("the map can commit more mixed NPCs than fit in one peer view",
		Session.Publish(CaptureMixedNpcs(10, Npcs, Mutants), Host.Now)))
	{
		return false;
	}
	const auto Near = Npcs.front().State.Body;
	const auto Far = Mutants.front().State.Body;
	Host.Pump();
	const auto FirstView = Host.Baseline(A);
	const auto SecondView = Host.Baseline(B);
	bool Passed = Expect("peers get bounded baselines selected around their own survivor",
		FirstView && SecondView && FirstView->GetRecords().size() == 18 && SecondView->GetRecords().size() == 18 &&
		HasBody(*FirstView, Near) && !HasBody(*FirstView, Far) && !HasBody(*SecondView, Near) && HasBody(*SecondView, Far));
	if (!Host.CompleteJoin(A) || !Host.CompleteJoin(B))
	{
		return false;
	}

	Network.Frames.clear();
	Network.Blocked = std::pair(A, MessageType::CatchUpStateEvent);
	Passed &= Expect("moving one survivor can change only its visible roster", Session.Publish(CaptureMixedNpcs(11, Npcs, Mutants, 1000.f), Host.Now));
	Host.Pump();
	Passed &= Expect("a peer waiting for a visibility change cannot block the other peer's live poses",
		Network.Count(A, MessageType::SnapshotBatch) == 0 && Network.Count(B, MessageType::SnapshotBatch) > 0);
	Network.Blocked.reset();
	Host.Pump();
	const auto Hidden = Wire::DecodeCatchUpRemoval(Network.Find(A, MessageType::CatchUpStateEvent));
	const auto Entered = std::ranges::find_if(Network.Frames, [&](const SentFrame& Frame) {
		const auto Spawn = DecodeCatchUpSpawn(Frame.Bytes);
		return Frame.Peer == A && Spawn && Wire::GetPublicCombatantState(Spawn->Snapshot).Body == Far;
	});
	const auto Spawned = Entered == Network.Frames.end() ? std::nullopt : DecodeCatchUpSpawn(Entered->Bytes);
	const auto LiveA = Wire::CombatantSnapshotBatch::Decode(Network.Find(A, MessageType::SnapshotBatch));
	const auto LiveB = Wire::CombatantSnapshotBatch::Decode(Network.Find(B, MessageType::SnapshotBatch));
	Passed &= Expect("peer visibility exit and entry advance only that peer's reliable frontier",
		Hidden && Hidden->GetMessage().Body == Near && Hidden->GetMessage().VisibilityOnly && Spawned &&
		Spawned->Snapshot == Wire::CombatantSnapshot{Mutants.front()} &&
		Spawned->StateEventSequence == Hidden->GetMessage().StateEventSequence + 1 &&
		LiveA && LiveA->GetHeader().RequiredEventWatermark == Spawned->StateEventSequence &&
		LiveB && LiveB->GetHeader().RequiredEventWatermark == 0 &&
		Network.Count(A, MessageType::CatchUpStateEvent) == 2 && Network.Count(B, MessageType::CatchUpStateEvent) == 0);

	Network.Frames.clear();
	Passed &= Expect("a stalker that left view still exists in the same map lifetime",
		Session.Publish(CaptureMixedNpcs(12, Npcs, Mutants), Host.Now));
	Host.Pump();
	const auto HiddenMutant = Wire::DecodeCatchUpRemoval(Network.Find(A, MessageType::CatchUpStateEvent));
	Passed &= Expect("mutant interest exit preserves the lifetime and allows the stalker to re-enter with its original birth",
		HiddenMutant && HiddenMutant->GetMessage().VisibilityOnly && HiddenMutant->GetMessage().Body == Far &&
		std::ranges::any_of(Network.Frames, [&](const SentFrame& Frame) {
			const auto Spawn = DecodeCatchUpSpawn(Frame.Bytes);
			return Frame.Peer == A && Spawn && Wire::GetPublicCombatantState(Spawn->Snapshot).Body == Near;
		}) && Network.Count(B, MessageType::CatchUpStateEvent) == 0 && Network.Closed.empty());
	return Passed;
}

bool CheckNpcCommittedLifecycle()
{
	using Wire::MessageType;
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	const auto Npc = NpcAt(40, 4.f);
	bool Passed = Expect("survivor profiles cannot occupy the reserved NPC participant space",
		!Session.Admit(C, Grant(C, CoopNpcParticipantBase), Third, Host.Now));
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now) || !Session.Admit(B, Grant(B, 2), Second, Host.Now))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	if (!Session.Publish(CaptureNpcs(10, xr_span(&Npc, 1)), Host.Now))
	{
		return false;
	}
	Host.Pump();
	if (!Host.CompleteJoin(A))
	{
		return false;
	}
	Host.Loaded(B);
	Network.Blocked = std::pair(B, MessageType::BaselineEnd);
	if (!Session.Publish(CaptureNpcs(11, xr_span(&Npc, 1)), Host.Now))
	{
		return false;
	}
	Host.Pump();
	auto Corpse = Npc;
	Corpse.State.Flags = Wire::SnapshotStalkerDead;
	Network.DropNext = std::pair(A, MessageType::SnapshotBatch);
	if (Expect("the committed tick can mark a visible stalker dead and retain its body",
		Session.Publish(CaptureNpcs(12, xr_span(&Corpse, 1)), Host.Now)))
	{
		Network.Blocked.reset();
		Host.Pump();
		const auto Late = Host.Baseline(B);
		const auto DeathA = DecodeCatchUpCombatant(Network.Find(A, MessageType::CatchUpStateEvent));
		const auto DeathB = DecodeCatchUpCombatant(Network.Find(B, MessageType::CatchUpStateEvent));
		Passed &= Expect("an in-flight baseline catches up the death even when the live pose was dropped",
			Late && HasBody(*Late, Npc.State.Body) && DeathA && DeathB &&
			DeathA->Change == CatchUpCombatantChange::StalkerDeath && DeathB->Change == CatchUpCombatantChange::StalkerDeath &&
			DeathA->Snapshot == Wire::CombatantSnapshot(Corpse) && DeathB->Snapshot == DeathA->Snapshot &&
			Network.Count(A, MessageType::CatchUpStateEvent) == 1 && Network.Count(B, MessageType::CatchUpStateEvent) == 1 &&
			Network.Closed.empty());
		Passed &= Expect("death is irreversible for the same map lifetime",
			!Session.Publish(CaptureNpcs(13, xr_span(&Npc, 1)), Host.Now) &&
			Session.Publish(CaptureNpcs(13, xr_span(&Corpse, 1)), Host.Now));
		Host.Pump();
		Passed &= Expect("later corpse poses do not send another death event",
			Network.Count(A, MessageType::CatchUpStateEvent) == 1);
	}
	else
	{
		Passed = false;
	}

	Passed &= Expect("the worker can explicitly remove the old lifetime", Session.Publish(CaptureNpcs(14, {}), Host.Now));
	Passed &= Expect("a removed map lifetime cannot reappear in a newer capture",
		!Session.Publish(CaptureNpcs(15, xr_span(&Npc, 1)), Host.Now));
	const auto Replacement = NpcAt(Npc.State.Body.ObjectId, 5.f, Npc.State.Body.Generation + 1);
	auto Invalid = NpcAt(41, 5.f);
	Invalid.AnimationProfileId = 0;
	const xr_array InvalidCapture{Replacement, Invalid};
	Passed &= Expect("a malformed record rejects the entire capture",
		!Session.Publish(CaptureNpcs(15, InvalidCapture), Host.Now));
	Passed &= Expect("a rejected capture leaves its tick and all valid births available for retry",
		Session.Publish(CaptureNpcs(15, xr_span(&Replacement, 1)), Host.Now));
	Host.Pump();

	Network.Frames.clear();
	const auto Next = NpcAt(Npc.State.Body.ObjectId, 6.f, Replacement.State.Body.Generation + 1);
	Passed &= Expect("a new birth may occupy a slot in the same commit that removes its predecessor",
		Session.Publish(CaptureNpcs(16, xr_span(&Next, 1)), Host.Now));
	Host.Pump();
	const auto Retired = Wire::DecodeCatchUpDespawn(Network.Find(A, MessageType::CatchUpStateEvent));
	const auto Spawned = std::ranges::find_if(Network.Frames, [](const auto& Frame) {
		return Frame.Peer == A && DecodeCatchUpSpawn(Frame.Bytes).has_value();
	});
	Passed &= Expect("same-tick slot reuse retires the predecessor before spawning its successor",
		Retired && Retired->GetMessage().Body == Replacement.State.Body && Spawned != Network.Frames.end() &&
		DecodeCatchUpSpawn(Spawned->Bytes)->Snapshot == Wire::CombatantSnapshot(Next));
	return Passed;
}

bool CheckMutantCommittedLifecycle()
{
	using Wire::MessageType;
	Fixture Host;
	auto& Session = Host.Session;
	auto& Network = Host.Network;
	const auto Mutant = MutantAt(40, 4.f);
	const xr_array Stalkers{NpcAt(41, 5.f)};
	const auto Publish = [&](u32 Tick, const Wire::MutantCombatantSnapshot& Creature)
	{
		const auto WorkerReply = CaptureMixedNpcs(Tick, Stalkers, xr_span(&Creature, 1));
		const auto Packet = EncodeMapGameplayReply(WorkerReply);
		const auto Decoded = Packet ? DecodeMapGameplayReply(Packet->Header, {WorkerReply.Key, 0}, Packet->Payload()) : std::nullopt;
		return Decoded && Session.Publish(*Decoded, Host.Now);
	};
	if (!Session.Admit(A, Grant(A, 1), First, Host.Now) || !Session.Admit(B, Grant(B, 2), Second, Host.Now))
	{
		return false;
	}
	Host.Pump();
	Host.Loaded(A);
	if (!Publish(10, Mutant))
	{
		return false;
	}
	Host.Pump();
	const auto Initial = Host.Baseline(A);
	bool Passed = Expect("a mixed baseline installs each native kind under its own body reference",
		Initial && HasBody(*Initial, Mutant.State.Body) && HasBody(*Initial, Stalkers.front().State.Body) &&
		std::ranges::find(Initial->GetRecords(), Wire::CombatantSnapshot{Mutant}) != Initial->GetRecords().end());
	if (!Host.CompleteJoin(A))
	{
		return false;
	}

	Network.Frames.clear();
	Host.Loaded(B);
	Network.Blocked = std::pair(B, MessageType::BaselineEnd);
	if (!Publish(11, Mutant))
	{
		return false;
	}
	Host.Pump();
	const auto Live = Wire::CombatantSnapshotBatch::Decode(Network.Find(A, MessageType::SnapshotBatch));
	Passed &= Expect("the active peer gets the committed mutant pose in a live batch",
		Live && std::ranges::find(Live->GetRecords(), Wire::CombatantSnapshot{Mutant}) != Live->GetRecords().end());

	auto Corpse = Mutant;
	Corpse.State.Flags = Wire::SnapshotMutantDead;
	Network.DropNext = std::pair(A, MessageType::SnapshotBatch);
	Passed &= Expect("the commit accepts a mutant death alongside a living stalker", Publish(12, Corpse));
	Network.Blocked.reset();
	Host.Pump();
	const auto DeathA = DecodeCatchUpCombatant(Network.Find(A, MessageType::CatchUpStateEvent));
	const auto DeathB = DecodeCatchUpCombatant(Network.Find(B, MessageType::CatchUpStateEvent));
	Passed &= Expect("the active peer and the peer catching up get the same reliable mutant death",
		DeathA && DeathB && DeathA->Change == CatchUpCombatantChange::MutantDeath &&
		DeathB->Change == DeathA->Change && DeathB->Snapshot == DeathA->Snapshot && DeathA->Snapshot == Wire::CombatantSnapshot{Corpse} &&
		Network.Count(A, MessageType::CatchUpStateEvent) == 1 && Network.Count(B, MessageType::CatchUpStateEvent) == 1);

	auto Conflict = MutantAt(41, 5.f, 2);
	const auto SameBirthStalker = NpcAt(Mutant.State.Body.ObjectId, 5.f);
	const auto BorrowedSurvivor = MutantAt(First.ObjectId, 1.f);
	auto ChangedProfile = Corpse;
	++ChangedProfile.AnimationProfileId;
	auto Overflow = CaptureMixedNpcs(13, Stalkers, {});
	Overflow.Capture->MutantCount = MaxWorkerNpcs;
	Passed &= Expect("the coordinator rejects a mixed capture above the shared limit before reading its records",
		!Session.Publish(Overflow, Host.Now));
	Passed &= Expect("a mutant corpse cannot resurrect within its birth", !Publish(13, Mutant));
	Passed &= Expect("a mutant's animation profile stays fixed for its birth", !Publish(13, ChangedProfile));
	Passed &= Expect("mutant and stalker records cannot share an object slot across generations", !Publish(13, Conflict));
	Passed &= Expect("a mutant cannot use an active survivor slot", !Publish(13, BorrowedSurvivor));
	Passed &= Expect("a mutant cannot change kind within its birth",
		!Session.Publish(CaptureNpcs(13, xr_span(&SameBirthStalker, 1)), Host.Now));
	Passed &= Expect("a valid capture can still commit at the tick of the rejected attempts", Publish(13, Corpse));

	Network.Frames.clear();
	const auto NewStalker = NpcAt(Mutant.State.Body.ObjectId, 6.f, Mutant.State.Body.Generation + 1);
	Passed &= Expect("a later birth may use the retired mutant's slot for a different type",
		Session.Publish(CaptureNpcs(14, xr_span(&NewStalker, 1)), Host.Now));
	Host.Pump();
	const auto Retired = Wire::DecodeCatchUpDespawn(Network.Find(A, MessageType::CatchUpStateEvent));
	const auto Spawned = std::ranges::find_if(Network.Frames, [&](const SentFrame& Frame) {
		const auto Spawn = DecodeCatchUpSpawn(Frame.Bytes);
		return Frame.Peer == A && Spawn && Spawn->Snapshot == Wire::CombatantSnapshot{NewStalker};
	});
	Passed &= Expect("slot reuse retires the mutant life before publishing its successor",
		Retired && Retired->GetMessage().Body == Mutant.State.Body && Spawned != Network.Frames.end() &&
		DecodeCatchUpSpawn(Spawned->Bytes)->StateEventSequence > Retired->GetMessage().StateEventSequence);
	return Passed;
}

bool CheckWorkerPeerIsolation()
{
	constexpr MapWorker AnotherWorker{1, 3};
	MapReplicationSession Failed(World, Worker, "failed_map", "1.0");
	MapReplicationSession Healthy(World, AnotherWorker, "healthy_map", "1.0");
	Transport Network;
	auto OtherGrant = Grant(B, 2);
	OtherGrant.Lease.Worker = AnotherWorker;
	if (!Failed.Admit(A, Grant(A, 1), First, 1) || !Healthy.Admit(B, OtherGrant, Second, 1))
	{
		return false;
	}
	Failed.ClosePeers(Network);
	Failed.ClosePeers(Network);
	Failed.Pump(Network, 2);
	Healthy.Pump(Network, 2);
	return Expect("failing a map closes only the peers assigned to that replication session",
		!Failed.HasPeers() && Healthy.HasPeers() && Network.Closed == std::vector{A} &&
		Network.Find(A, Wire::MessageType::CoopMapAssignment).empty() &&
		!Network.Find(B, Wire::MessageType::CoopMapAssignment).empty());
}
}

bool Run()
{
	const bool Replicated = CheckReplication();
	const bool Relayed = CheckActionRelay();
	const bool Felt = CheckViewCueRelay();
	const bool Health = CheckOwnerHealthRelay();
	const bool Equipment = CheckOwnerEquipmentRelay();
	const bool Inventory = CheckOwnerInventoryRelay();
	const bool Mixed = CheckMixedPublicRoster();
	const bool Views = CheckNpcPeerViews();
	const bool Lifetimes = CheckNpcCommittedLifecycle();
	const bool Mutants = CheckMutantCommittedLifecycle();
	return CheckWorkerPeerIsolation() && Replicated && Relayed && Felt && Health && Equipment && Inventory && Mixed && Views &&
		Lifetimes && Mutants;
}
}
