#include "CoopMapReplication.h"
#include "CatchUpDespawn.h"
#include "CombatantBarrier.h"

#include <algorithm>
#include <cstdio>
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
		Frames.push_back({Peer, Wire::MessageType::SnapshotBatch, {Bytes.begin(), Bytes.end()}});
		return SnapshotSendAttempt::Accepted;
	}

	void ClosePeer(TransportPeer Peer) noexcept override { Closed.push_back(Peer); }

	xr_span<const u8> Find(TransportPeer Peer, Wire::MessageType Type) const
	{
		const auto Frame = std::ranges::find_if(Frames, [&](const SentFrame& Item) { return Item.Peer == Peer && Item.Type == Type; });
		return Frame == Frames.end() ? xr_span<const u8>{} : xr_span<const u8>(Frame->Bytes);
	}

	std::optional<std::pair<TransportPeer, Wire::MessageType>> Blocked;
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

	void Input(TransportPeer Peer, JoinIdentity Source, EntityRef Body, u32 Sequence, s8 Forward = 127)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const UserCommand Command{Sequence, 0, Forward, 0, 0, 0, 0};
		const auto Size = Wire::EncodePlayerInput({Source, 3, Body}, xr_span(&Command, 1), {}, Bytes);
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
		Appeared && Appeared->Snapshot.State.Body == Second && Appeared->Identity == Identity(A) && Live &&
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
		Change && Change->Snapshot.State.Body == Third && LateBarrier &&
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
	return CheckReplication() && CheckWorkerPeerIsolation();
}
}
