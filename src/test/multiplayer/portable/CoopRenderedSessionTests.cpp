#include "../../../xrGame/Multiplayer/CoopRenderedSession.h"
#include "../../../xrNetServer/Multiplayer/CatchUpDespawn.h"

#include <algorithm>
#include <cstdio>

namespace CoopRenderedSessionTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
constexpr WorldIdentity World{45, 7};
constexpr JoinIdentity Connection{45, 7, 9};
constexpr MapLease Lease{{0, 3}, 2};
constexpr EntityRef First{7, 23, 1}, Second{8, 24, 1};
constexpr ActorAssignment Assignment{Connection, Lease, First};
constexpr LanJoinKey Key{5, 1};
constexpr JoinBarrier Barrier{3, 21, 12, 8};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

Wire::HumanCombatantSnapshot Survivor(ParticipantId Player, EntityRef Body, f32 X)
{
	return {{.Participant = Player, .Body = Body, .BodyProfileId = CoopSurvivorBodyProfile,
		.Position = {X, 2, 3}, .Velocity = {0, 0, 0}}};
}

class TestWorld final : public ICoopRenderedWorld
{
public:
	bool OpenMap(const LanMapAssignment& Map) noexcept override
	{
		++Opens;
		return Map.MapName == "mp_source" && Map.MapVersion == "1.0" && Map.Body == First && CanOpen;
	}

	void CloseMap() noexcept override
	{
		++Closes;
		Bodies.fill({});
		Bound = false;
	}

	bool ApplyRoster(xr_span<const Wire::CombatantSnapshot> Records, bool Initial) noexcept override
	{
		Initial ? ++Baselines : ++Barriers;
		Bodies.fill({});
		for (const auto& Entry : Records)
		{
			if (!Spawn(std::get<Wire::HumanCombatantSnapshot>(Entry)))
			{
				return false;
			}
		}
		return true;
	}

	bool Spawn(const Wire::HumanCombatantSnapshot& Snapshot) noexcept override
	{
		auto& Body = Bodies[Snapshot.State.Participant.Value - 1];
		if (Body)
		{
			return false;
		}
		Body = Snapshot.State;
		return true;
	}

	bool Retire(EntityRef Body) noexcept override
	{
		for (auto& Record : Bodies)
		{
			if (Record && Record->Body == Body)
			{
				Record.reset();
				return true;
			}
		}
		return false;
	}

	bool ApplyPose(const Wire::SnapshotBatchHeader&, const Wire::HumanCombatantSnapshot& Snapshot) noexcept override
	{
		auto& Body = Bodies[Snapshot.State.Participant.Value - 1];
		if (!Body || Body->Body != Snapshot.State.Body)
		{
			return false;
		}
		Body = Snapshot.State;
		return true;
	}

	bool EnableControls(ActorAssignment Target, JoinBarrier Confirmed, const ClientCatchUp& CatchUp) noexcept override
	{
		++Binds;
		Bound = Target == Assignment && Confirmed == Barrier && CatchUp.GetAppliedBarrier() == Barrier;
		return Bound;
	}

	xr_array<std::optional<Wire::PublicCombatantState>, 2> Bodies;
	unsigned Opens = 0, Closes = 0, Baselines = 0, Barriers = 0, Binds = 0;
	bool CanOpen = true;
	bool Bound = false;
};

class TestPackets final : public ICoopClientPackets
{
public:
	ReliableSendAttempt SendControl(xr_span<const u8> Packet) noexcept override
	{
		if (Blocked)
		{
			return ReliableSendAttempt::Backpressured;
		}
		return Save(Packet);
	}

	ReliableSendAttempt SendCommand(xr_span<const u8> Packet) noexcept override
	{
		return Save(Packet);
	}

	ReliableSendAttempt Save(xr_span<const u8> Packet) noexcept
	{
		LastSize = Packet.size();
		std::ranges::copy(Packet, Last.begin());
		++Count;
		return ReliableSendAttempt::Accepted;
	}

	xr_span<const u8> LastPacket() const { return xr_span(Last).first(LastSize); }
	xr_array<u8, Wire::MaxMessageSize> Last;
	std::size_t LastSize = 0;
	u32 Count = 0;
	bool Blocked = false;
};

class Fixture
{
public:
	template<class Message, class Encode>
	bool Deliver(Message Frame, Encode Make)
	{
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Make(Frame, Bytes);
		return Size && Session.Receive(xr_span(Bytes).first(*Size), ++Now);
	}

	bool Assign()
	{
		return Deliver(LanMapAssignment{{{World, 1, 1}, Lease, Connection.ConnectionEpoch, 1}, First, "mp_source", "1.0"},
			EncodeLanMapAssignment);
	}

	bool Start()
	{
		return Session.Start(Key, ++Now) && Session.PumpOutput(Packets, ++Now);
	}

	bool Load()
	{
		return Start() && Wire::DecodeClientHello(Packets.LastPacket()) && Assign() && Session.PumpOutput(Packets, ++Now) &&
			Wire::DecodeClientMapLoaded(Packets.LastPacket()).has_value();
	}

	bool Baseline()
	{
		xr_array<u8, MaxCombatantBaselineBytes> Bytes;
		const Wire::CombatantSnapshot Record = Survivor({1}, First, 1);
		const auto Manifest = EncodeCombatantBaseline({Barrier.BaselineId, 10, Barrier.EventWatermark}, xr_span(&Record, 1), Bytes);
		return Manifest &&
			Deliver(Wire::BaselineBegin{Connection, 1, *Manifest}, Wire::EncodeBaselineBegin) &&
			Deliver(Wire::BaselineChunk{Connection, 2, Barrier.BaselineId, 0, xr_span(Bytes).first(Manifest->ByteCount)}, Wire::EncodeBaselineChunk) &&
			Deliver(Wire::BaselineEnd{Connection, 3, Barrier.BaselineId}, Wire::EncodeBaselineEnd);
	}

	bool SendBarrier()
	{
		xr_array<u8, MaxCombatantBaselineBytes> Bytes;
		const Wire::CombatantSnapshot Record = Survivor({1}, First, 2);
		const auto Manifest = EncodeCombatantBaseline({Barrier.BaselineId, Barrier.SnapshotTick, Barrier.EventWatermark},
			xr_span(&Record, 1), Bytes);
		return Manifest &&
			Deliver(Wire::ServerJoinBarrier{Connection, 4, Barrier}, Wire::EncodeServerJoinBarrier) &&
			Deliver(Wire::CombatantBarrierChunk{Connection, 5, Barrier, Manifest->ByteCount, 1, 0,
				xr_span(Bytes).first(Manifest->ByteCount)}, Wire::EncodeCombatantBarrierChunk);
	}

	bool Confirm(JoinIdentity Peer = Connection, JoinBarrier ActiveBarrier = Barrier)
	{
		return Deliver(Wire::ServerJoinBarrier{Peer, 6, ActiveBarrier}, EncodeCoopControlReady);
	}

	bool Pose(EntityRef Body, u32 Tick, u32 Watermark, f32 X, JoinIdentity Peer = Connection)
	{
		xr_array<u8, Wire::HumanCombatantRecordSize> RecordBytes;
		const auto Snapshot = Wire::EncodeCombatantSnapshot(Survivor({Body == First ? 1u : 2u}, Body, X), RecordBytes);
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Snapshot ? Wire::EncodeSnapshotBatch({Peer, Tick, Tick, Tick, 0, Watermark},
			xr_span(&*Snapshot, 1), Bytes) : std::unexpected(Wire::BoundMessageError::InvalidPayload);
		return Size && Session.Receive(xr_span(Bytes).first(*Size), ++Now);
	}

	TestWorld Presentation;
	TestPackets Packets;
	RenderedCoopSession Session{Presentation};
	u64 Now = 1;
};

bool CheckJoinAndLive()
{
	Fixture Client;
	if (!Expect("the client sends its run key, opens the supplied map and reports it loaded", Client.Load()))
	{
		return false;
	}
	bool Passed = Expect("only the correct coordinator confirmation can bind controls",
		Client.Confirm() && !Client.Presentation.Bound && Client.Session.HasMap() && Client.Presentation.Opens == 1 &&
		Client.Baseline() && Client.SendBarrier() && Client.Presentation.Baselines == 1 && Client.Presentation.Barriers == 1);
	const CapturedActorInput Input{Assignment, {0, 11, 127, 0, 0, 0, 0}};
	Client.Packets.Blocked = true;
	const u32 SentBeforeReady = Client.Packets.Count;
	Passed &= Expect("a submitted barrier is applied without enabling controls while acknowledgement is blocked",
		Client.Session.PumpOutput(Client.Packets, ++Client.Now) && Client.Confirm() &&
		Client.Session.SendInput(Client.Packets, Input) && !Client.Presentation.Bound &&
		Client.Packets.Count == SentBeforeReady);
	Client.Packets.Blocked = false;
	Passed &= Expect("the client acknowledges exactly the applied barrier",
		Client.Session.PumpOutput(Client.Packets, ++Client.Now) &&
		Wire::DecodeReadyAcknowledgement(Client.Packets.LastPacket()).transform([](auto Ack) { return Ack.Barrier; }) == Barrier);
	auto Obsolete = Barrier;
	--Obsolete.BarrierId;
	Passed &= Expect("an old barrier and a different connection epoch leave input closed",
		Client.Confirm(Connection, Obsolete) && Client.Confirm({45, 7, 8}) && !Client.Presentation.Bound &&
		Client.Pose(First, 13, Barrier.EventWatermark, 12) && Client.Presentation.Bodies[0]->Position[0] == 2);
	Passed &= Expect("matching confirmation binds exactly once and unlocks scoped player input",
		Client.Confirm() && Client.Confirm() && Client.Presentation.Bound && Client.Presentation.Binds == 1 &&
		Client.Session.SendInput(Client.Packets, Input) &&
		Wire::PlayerInput::Decode(Client.Packets.LastPacket()).transform([](auto Sent) { return Sent.GetHeader().Body; }) == First);
	Passed &= Expect("a future pose waits for the reliable spawn and is then presented",
		Client.Pose(Second, 14, 9, 4) && !Client.Presentation.Bodies[1] &&
		Client.Deliver(CatchUpSpawn{Connection, 9, Barrier.BaselineId, 9, 9, 13, Survivor({2}, Second, 3)}, EncodeCatchUpSpawn) &&
		Client.Presentation.Bodies[1] && Client.Presentation.Bodies[1]->Position[0] == 4);
	Passed &= Expect("old snapshots and commands for another lease leave the presentation untouched",
		Client.Pose(Second, 13, 9, 22) && Client.Pose(Second, 15, 9, 22, {45, 7, 8}) &&
		Client.Presentation.Bodies[1]->Position[0] == 4 &&
		Client.Session.SendInput(Client.Packets, {{{45, 7, 9}, {{0, 3}, 1}, First}, Input.Command}));
	Passed &= Expect("a reliable retirement rejects a delayed pose for the retired generation",
		Client.Deliver(Wire::CatchUpDespawn{Connection, 10, Barrier.BaselineId, 10, 10, 15, {2}, Second}, Wire::EncodeCatchUpDespawn) &&
		Client.Pose(Second, 16, 10, 6) && !Client.Presentation.Bodies[1]);
	Client.Session.Close();
	Client.Session.Close();
	Passed &= Expect("closing detaches the controls and closes the loaded map once",
		Client.Presentation.Closes == 1 && !Client.Presentation.Bound && Client.Session.State() == RenderedCoopState::Closed);
	return Passed;
}
bool CheckJoinOptions()
{
	const auto Join = ParseRenderedCoopJoin("coop/192.168.10.4:5445/0102030405060708090a0b0c0d0e0f10");
	bool Passed = Expect("join command parses the direct IPv4 address, port and run key",
		Join && Join->IPv4 == 0xc0a80a04 && Join->Port == 5445 && Join->Key.front() == 1 && Join->Key.back() == 16);
	for (const xr_string_view Invalid : {"coop/127.0.0.1:0/0102030405060708090a0b0c0d0e0f10",
		"coop/256.0.0.1:5445/0102030405060708090a0b0c0d0e0f10",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0fxx",
		"coop/127.0.0.1:5445/00000000000000000000000000000000",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0f10/name=test"})
	{
		Passed &= Expect("invalid endpoints, keys and extra options are rejected", !ParseRenderedCoopJoin(Invalid));
	}
	return Passed;
}

bool CheckLoadingFailure()
{
	Fixture Unavailable;
	Unavailable.Presentation.CanOpen = false;
	bool Passed = Expect("map open failure closes cleanly before sending map-loaded",
		Unavailable.Start() && !Unavailable.Assign() && Unavailable.Presentation.Opens == 1 &&
		Unavailable.Presentation.Closes == 0 && Unavailable.Session.State() == RenderedCoopState::Failed);
	Fixture Cancelled;
	Passed &= Expect("the loading client can be cancelled before it owns any map", Cancelled.Start());
	Cancelled.Session.Close();
	Passed &= Expect("late assignment after cancellation cannot reopen the map",
		Cancelled.Assign() && Cancelled.Presentation.Opens == 0 && Cancelled.Presentation.Closes == 0);
	Fixture Partial;
	Passed &= Expect("a second client session loads a fresh map independently", Partial.Load());
	Partial.Session.Close();
	Passed &= Expect("closing during synchronization releases a loaded map before control binding",
		Partial.Presentation.Closes == 1 && Partial.Presentation.Binds == 0);
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckJoinAndLive();
	Passed &= CheckLoadingFailure();
	Passed &= CheckJoinOptions();
	return Passed;
}
}
