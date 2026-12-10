#include "../../../xrGame/Multiplayer/CoopRenderedSession.h"
#include "../../../xrGame/Multiplayer/CoopPresentationRoster.h"
#include "../../../xrGame/Multiplayer/CoopMutantVisualPlan.h"
#include "../../../xrNetServer/Multiplayer/CatchUpDespawn.h"
#include "../../../xrNetServer/Multiplayer/CoopHealthMessage.h"
#include "../../../xrNetServer/Multiplayer/CoopConditionMessage.h"
#include "../../../xrNetServer/Multiplayer/CoopEquipmentMessage.h"
#include "../../../xrNetServer/Multiplayer/CoopWeaponProfile.h"
#include "../../../xrNetServer/Multiplayer/ViewCueMessage.h"
#include "../../../xrNetServer/Multiplayer/WireEndian.h"

#include <algorithm>
#include <cstdio>
#include <numbers>
#include <vector>

namespace CoopRenderedSessionTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
constexpr WorldIdentity World{45, 7};
constexpr JoinIdentity Connection{45, 7, 9};
constexpr MapLease Lease{{0, 3}, 2};
constexpr JoinIdentity Destination{45, 7, 10}, Return{45, 7, 11};
constexpr MapLease DestinationLease{{1, 4}, 3}, ReturnLease{{0, 3}, 4};
constexpr EntityRef First{7, 23, 1}, Second{8, 24, 1};
constexpr ActorAssignment Assignment{Connection, Lease, First};
constexpr ActorAssignment DestinationAssignment{Destination, DestinationLease, First};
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
		if (Mounted || Map.MapName != ExpectedMap || Map.MapVersion != "1.0" || Map.Body != First || !CanOpen)
		{
			return false;
		}
		Mounted = true;
		return true;
	}

	void CloseMap() noexcept override
	{
		++Closes;
		Mounted = false;
		Bodies.fill({});
		Npc.reset();
		Mutant.reset();
		Bound = false;
	}

	bool ApplyRoster(xr_span<const Wire::CombatantSnapshot> Records, bool Initial) noexcept override
	{
		Initial ? ++Baselines : ++Barriers;
		Bodies.fill({});
		Npc.reset();
		Mutant.reset();
		for (const auto& Entry : Records)
		{
			if (!Spawn(Entry))
			{
				return false;
			}
		}
		return true;
	}

	bool Spawn(const Wire::CombatantSnapshot& Snapshot) noexcept override
	{
		if (const auto* Stalker = std::get_if<Wire::StalkerCombatantSnapshot>(&Snapshot))
		{
			if (Npc)
			{
				return false;
			}
			Npc = *Stalker;
			return true;
		}
		if (const auto* Creature = std::get_if<Wire::MutantCombatantSnapshot>(&Snapshot))
		{
			if (Mutant)
			{
				return false;
			}
			Mutant = *Creature;
			return true;
		}
		const auto& State = Wire::GetPublicCombatantState(Snapshot);
		auto& Body = Bodies[State.Participant.Value - 1];
		if (Body)
		{
			return false;
		}
		Body = State;
		return true;
	}

	bool Retire(EntityRef Body) noexcept override
	{
		if (Npc && Npc->State.Body == Body)
		{
			Npc.reset();
			return true;
		}
		if (Mutant && Mutant->State.Body == Body)
		{
			Mutant.reset();
			return true;
		}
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

	bool ApplyPose(const Wire::SnapshotBatchHeader&, const Wire::CombatantSnapshot& Snapshot) noexcept override
	{
		if (const auto* Stalker = std::get_if<Wire::StalkerCombatantSnapshot>(&Snapshot))
		{
			if (!Npc || Npc->State.Body != Stalker->State.Body)
			{
				return false;
			}
			Npc = *Stalker;
			++NpcPoseUpdates;
			return true;
		}
		if (const auto* Creature = std::get_if<Wire::MutantCombatantSnapshot>(&Snapshot))
		{
			if (!Mutant || Mutant->State.Body != Creature->State.Body)
			{
				return false;
			}
			Mutant = *Creature;
			++MutantPoseUpdates;
			return true;
		}
		const auto& State = Wire::GetPublicCombatantState(Snapshot);
		auto& Body = Bodies[State.Participant.Value - 1];
		if (!Body || Body->Body != State.Body)
		{
			return false;
		}
		Body = State;
		return true;
	}

	bool EnableControls(ActorAssignment Target, JoinBarrier Confirmed, const ClientCatchUp& CatchUp) noexcept override
	{
		++Binds;
		Bound = Target == ExpectedAssignment && Confirmed == Barrier && CatchUp.GetAppliedBarrier() == Barrier;
		return Bound;
	}

	void PresentViewCues(EntityRef Body, const ViewCues& Cues) noexcept override
	{
		Felt.push_back({Body, Cues});
	}

	struct FeltCues
	{
		EntityRef Body;
		ViewCues Cues;

		bool operator==(const FeltCues&) const = default;
	};

	xr_array<std::optional<Wire::PublicCombatantState>, 2> Bodies;
	std::optional<Wire::StalkerCombatantSnapshot> Npc;
	std::optional<Wire::MutantCombatantSnapshot> Mutant;
	unsigned NpcPoseUpdates = 0;
	unsigned MutantPoseUpdates = 0;
	std::vector<FeltCues> Felt;
	unsigned Opens = 0, Closes = 0, Baselines = 0, Barriers = 0, Binds = 0;
	xr_string_view ExpectedMap = "mp_source";
	ActorAssignment ExpectedAssignment = Assignment;
	bool Mounted = false;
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
		Hellos += Wire::DecodeClientHello(Packet).has_value();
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
	u32 Hellos = 0;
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

	bool Assign(JoinIdentity Peer = Connection, MapLease AssignedLease = Lease, xr_string_view Name = "mp_source", u32 Profile = 1)
	{
		return Deliver(LanMapAssignment{{{{Peer.ServerSession, Peer.WorldEpoch}, Profile, 1}, AssignedLease, Peer.ConnectionEpoch, 1}, First, Name, "1.0"},
			EncodeLanMapAssignment);
	}

	bool Start()
	{
		return Session.Start(Key, ++Now) && Session.PumpOutput(Packets, ++Now);
	}

	bool Load()
	{
		return Start() && Wire::DecodeClientHello(Packets.LastPacket()) && Assign() && Mount(Connection);
	}

	bool Mount(JoinIdentity Peer)
	{
		return Session.HasPendingMap() && Session.LoadPendingMap(++Now) && Session.PumpOutput(Packets, ++Now) &&
			Wire::DecodeClientMapLoaded(Packets.LastPacket()).transform([](auto Map) { return Map.Identity; }) == Peer;
	}

	bool Ready(JoinIdentity Peer = Connection, const std::optional<Wire::CombatantSnapshot>& Npc = {})
	{
		return Baseline(Peer, Npc) && SendBarrier(Peer, Npc) && Session.PumpOutput(Packets, ++Now) && Confirm(Peer) && Presentation.Bound;
	}

	bool Baseline(JoinIdentity Peer = Connection, const std::optional<Wire::CombatantSnapshot>& Npc = {})
	{
		xr_array<u8, MaxCombatantBaselineBytes> Bytes;
		const xr_array<Wire::CombatantSnapshot, 2> Records{Survivor({1}, First, 1), Npc.value_or(Wire::CombatantSnapshot{})};
		const auto Manifest = EncodeCombatantBaseline({Barrier.BaselineId, 10, Barrier.EventWatermark},
			xr_span(Records).first(Npc ? 2 : 1), Bytes);
		return Manifest &&
			Deliver(Wire::BaselineBegin{Peer, 1, *Manifest}, Wire::EncodeBaselineBegin) &&
			Deliver(Wire::BaselineChunk{Peer, 2, Barrier.BaselineId, 0, xr_span(Bytes).first(Manifest->ByteCount)}, Wire::EncodeBaselineChunk) &&
			Deliver(Wire::BaselineEnd{Peer, 3, Barrier.BaselineId}, Wire::EncodeBaselineEnd);
	}

	bool SendBarrier(JoinIdentity Peer = Connection, const std::optional<Wire::CombatantSnapshot>& Npc = {})
	{
		xr_array<u8, MaxCombatantBaselineBytes> Bytes;
		const xr_array<Wire::CombatantSnapshot, 2> Records{Survivor({1}, First, 2), Npc.value_or(Wire::CombatantSnapshot{})};
		const auto Manifest = EncodeCombatantBaseline({Barrier.BaselineId, Barrier.SnapshotTick, Barrier.EventWatermark},
			xr_span(Records).first(Npc ? 2 : 1), Bytes);
		return Manifest &&
			Deliver(Wire::ServerJoinBarrier{Peer, 4, Barrier}, Wire::EncodeServerJoinBarrier) &&
			Deliver(Wire::CombatantBarrierChunk{Peer, 5, Barrier, Manifest->ByteCount, Manifest->RecordCount, 0,
				xr_span(Bytes).first(Manifest->ByteCount)}, Wire::EncodeCombatantBarrierChunk);
	}

	bool Confirm(JoinIdentity Peer = Connection, JoinBarrier ActiveBarrier = Barrier)
	{
		return Deliver(Wire::ServerJoinBarrier{Peer, 6, ActiveBarrier}, EncodeCoopControlReady);
	}

	bool Pose(EntityRef Body, u32 Tick, u32 Watermark, f32 X, JoinIdentity Peer = Connection, u32 WeaponProfile = 0)
	{
		auto Record = Survivor({Body == First ? 1u : 2u}, Body, X);
		Record.State.WeaponProfileId = WeaponProfile;
		return PoseRecord(Record, Tick, Watermark, Peer);
	}

	bool PoseRecord(const Wire::CombatantSnapshot& Record, u32 Tick, u32 Watermark, JoinIdentity Peer = Connection)
	{
		xr_array<u8, Wire::MaxCombatantRecordSize> RecordBytes;
		const auto Snapshot = std::visit([&](const auto& Body) { return Wire::EncodeCombatantSnapshot(Body, RecordBytes); }, Record);
		xr_array<u8, Wire::MaxMessageSize> Bytes;
		const auto Size = Snapshot ? Wire::EncodeSnapshotBatch({Peer, Tick, Tick, Tick, 0, Watermark},
			xr_span(&*Snapshot, 1), Bytes) : std::unexpected(Wire::BoundMessageError::InvalidPayload);
		return Size && Session.Receive(xr_span(Bytes).first(*Size), ++Now);
	}

	bool Cue(const ViewCues& Cues, EntityRef Body = First, JoinIdentity Peer = Connection)
	{
		return Deliver(Wire::PlayerViewCues{Peer, 30, Body, Cues}, Wire::EncodeViewCues);
	}

	TestWorld Presentation;
	TestPackets Packets;
	RenderedCoopSession Session{Presentation};
	u64 Now = 1;
};

Wire::StalkerCombatantSnapshot Stalker(EntityRef Body, f32 X)
{
	return {{.Participant = {31}, .Body = Body, .BodyProfileId = 7, .Position = {X, 2, 3}}, 9,
		{3, 21, 12}, {}, Wire::SnapshotRootMotion::Simulation, Wire::SnapshotTraversal::None, 0};
}

Wire::MutantCombatantSnapshot Mutant(EntityRef Body)
{
	return {{.Participant = CoopNpcParticipant(Body.ObjectId), .Body = Body, .BodyProfileId = 12, .Position = {8, 2, 3}}, 19,
		{3, 21, 10}, {}, Wire::SnapshotRootMotion::Simulation, -12, 398};
}

bool CheckMutantCatchUpAndLive()
{
	constexpr EntityRef Body{40, 4, 1};
	const auto BaselineBody = Mutant(Body);
	auto Corpse = BaselineBody;
	Corpse.State.Flags = Wire::SnapshotMutantDead;
	Corpse.Action = {4, 0, 15};

	auto LateCorpse = Corpse;
	LateCorpse.Action.StartTick = 10;
	Fixture Late;
	bool Passed = Expect("a late join imports the mutant corpse from its baseline",
		Late.Load() && Late.Baseline(Connection, LateCorpse) && Late.Presentation.Mutant == LateCorpse);
	Passed &= Expect("the barrier and ready confirmation preserve the mutant corpse",
		Late.SendBarrier(Connection, LateCorpse) && Late.Session.PumpOutput(Late.Packets, ++Late.Now) &&
		Late.Confirm() && Late.Presentation.Bound && Late.Presentation.Mutant == LateCorpse && !Late.Presentation.Npc);

	auto Hidden = BaselineBody;
	Hidden.State.Flags = static_cast<u8>(Wire::SnapshotMutantVisibility::Hidden);
	auto Cloaked = BaselineBody;
	Cloaked.State.Flags = static_cast<u8>(Wire::SnapshotMutantVisibility::Cloaked);
	Fixture Concealed;
	Passed &= Expect("a late join and ready barrier retain the hidden mutant's body and visibility",
		Concealed.Load() && Concealed.Ready(Connection, Hidden) && Concealed.Presentation.Mutant == Hidden);
	Passed &= Expect("a reveal keeps the same body and a delayed concealed pose cannot reapply",
		Concealed.PoseRecord(Cloaked, 13, 8) && Concealed.Presentation.Mutant == Cloaked &&
		Concealed.PoseRecord(BaselineBody, 14, 8) && Concealed.Presentation.Mutant == BaselineBody &&
		Concealed.PoseRecord(Cloaked, 13, 8) && Concealed.Presentation.Mutant == BaselineBody);

	Fixture Client;
	if (!Expect("the active receiver accepts a typed mutant spawn into an empty slot",
		Client.Load() && Client.Ready() &&
		Client.Deliver(CatchUpSpawn{Connection, 9, Barrier.BaselineId, 9, 9, 13, BaselineBody}, EncodeCatchUpSpawn) &&
		Client.Presentation.Mutant == BaselineBody && !Client.Presentation.Npc))
	{
		return false;
	}
	auto Moving = BaselineBody;
	Moving.State.Position[0] = 9;
	Passed &= Expect("a live mutant snapshot reaches the mutant body through typed dispatch",
		Client.PoseRecord(Moving, 14, 9) && Client.Presentation.Mutant == Moving && Client.Presentation.MutantPoseUpdates == 1);

	const CatchUpCombatantEvent Death{Connection, 10, Barrier.BaselineId, 10, 10, 15, Corpse, CatchUpCombatantChange::MutantDeath};
	Passed &= Expect("reliable mutant death fences stale live poses and duplicate death frames",
		Client.Deliver(Death, EncodeCatchUpCombatant) && Client.Presentation.Mutant == Corpse &&
		Client.Deliver(Death, EncodeCatchUpCombatant) && Client.PoseRecord(Moving, 14, 9) &&
		Client.Presentation.Mutant == Corpse && Client.Presentation.MutantPoseUpdates == 2 &&
		Client.Session.State() == RenderedCoopState::Active);
	return Passed;
}

bool CheckStalkerSpawnWire()
{
	constexpr EntityRef Body{40, 4, 1};
	const auto Npc = Stalker(Body, 8.f);
	constexpr std::size_t HeaderBytes = 21;
	xr_array<u8, HeaderBytes + Wire::StalkerCombatantRecordSize> Payload{};
	auto Fields = xr_span(Payload);
	Wire::Detail::WriteLittleEndian(Fields.subspan<0, 4>(), Barrier.BaselineId);
	Wire::Detail::WriteLittleEndian(Fields.subspan<4, 4>(), Barrier.EventWatermark + 1);
	Wire::Detail::WriteLittleEndian(Fields.subspan<8, 8>(), u64{25});
	Wire::Detail::WriteLittleEndian(Fields.subspan<16, 4>(), Barrier.SnapshotTick + 1);
	Fields[20] = 3;
	const auto Record = Wire::EncodeCombatantSnapshot(Npc, Fields.subspan<HeaderBytes>());
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeEnvelope({Wire::MessageType::CatchUpStateEvent, Connection.ServerSession, Connection.WorldEpoch,
		Connection.ConnectionEpoch, 9}, Payload, Bytes);
	const auto Decoded = Size ? DecodeCatchUpSpawn(xr_span(Bytes).first(*Size)) : std::nullopt;
	bool Passed = Expect("catch-up accepts its typed stalker spawn record",
		Record && Decoded && Decoded->Snapshot == Wire::CombatantSnapshot(Npc));
	xr_array<u8, Wire::MaxMessageSize> Encoded;
	const auto Roundtrip = Decoded ? EncodeCatchUpSpawn(*Decoded, Encoded) : std::nullopt;
	Passed &= Expect("a stalker spawn round-trips the exact typed record",
		Roundtrip && Size == *Roundtrip && std::ranges::equal(xr_span(Bytes).first(*Size), xr_span(Encoded).first(*Roundtrip)));
	Fields[20] = 2;
	const auto WrongKind = Wire::EncodeEnvelope({Wire::MessageType::CatchUpStateEvent, Connection.ServerSession, Connection.WorldEpoch,
		Connection.ConnectionEpoch, 9}, Payload, Bytes);
	Passed &= Expect("a human spawn tag cannot disguise a stalker body", WrongKind && !DecodeCatchUpSpawn(xr_span(Bytes).first(*WrongKind)));
	return Passed;
}

bool CheckStalkerLifetime()
{
	constexpr EntityRef Old{40, 4, 1}, Replacement{40, 5, 2};
	const auto Initial = Stalker(Old, 8.f);
	const auto Moved = Stalker(Old, 11.f);
	const auto Fresh = Stalker(Replacement, 22.f);
	Fixture Client;
	bool Passed = Expect("a mixed baseline installs the NPC beside the controlled survivor",
		Client.Load() && Client.Ready(Connection, Initial) && Client.Presentation.Npc == Initial &&
		Client.Presentation.Bound && Client.Presentation.Bodies.front().has_value());
	Passed &= Expect("a live stalker pose carries its typed animation and body",
		Client.PoseRecord(Moved, 13, 8) && Client.Presentation.Npc == Moved);
	Passed &= Expect("retirement removes the NPC while the survivor stays active",
		Client.Deliver(Wire::CatchUpDespawn{Connection, 9, Barrier.BaselineId, 9, 9, 14, {31}, Old}, Wire::EncodeCatchUpDespawn) &&
		!Client.Presentation.Npc && Client.PoseRecord(Moved, 15, 9) && !Client.Presentation.Npc &&
		Client.Session.State() == RenderedCoopState::Active);
	Passed &= Expect("a typed replacement can reuse the object slot without accepting the retired pose",
		Client.Deliver(CatchUpSpawn{Connection, 10, Barrier.BaselineId, 10, 10, 16, Fresh}, EncodeCatchUpSpawn) &&
		Client.PoseRecord(Moved, 18, 10) && Client.Presentation.Npc == Fresh);
	return Passed;
}

bool CheckStalkerVisibilityAndDeath()
{
	Fixture Client;
	constexpr EntityRef Body{40, 4, 1};
	auto Npc = Stalker(Body, 8.f);
	Npc.State.Participant = {0x80000000u | Body.ObjectId};
	if (!Client.Load() || !Client.Ready(Connection, Npc))
	{
		return false;
	}
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Hide = Wire::EncodeCatchUpDespawn({Connection, 9, Barrier.BaselineId, 9, 9, 13,
		Npc.State.Participant, Body}, Bytes);
	if (!Hide)
	{
		return false;
	}
	constexpr std::size_t Kind = Wire::EnvelopeHeaderSize + 20;
	Bytes[Kind] = 5;
	const auto HideFrame = xr_span(Bytes).first(*Hide);
	const auto DecodedHide = Wire::DecodeCatchUpRemoval(HideFrame);
	xr_array<u8, Wire::MaxMessageSize> RoundTrip;
	const auto EncodedHide = DecodedHide ? Wire::EncodeCatchUpRemoval(DecodedHide->GetMessage(), RoundTrip) :
		std::unexpected(Wire::BoundMessageError::InvalidPayload);
	bool Passed = Expect("the visibility event round-trips separately from permanent despawn",
		DecodedHide && DecodedHide->GetMessage().VisibilityOnly && EncodedHide && !Wire::DecodeCatchUpDespawn(HideFrame) &&
		std::ranges::equal(HideFrame, xr_span(RoundTrip).first(*EncodedHide)));
	if (!Expect("a reliable visibility exit retires the presentation without retiring the lifetime",
		Client.Session.Receive(HideFrame, ++Client.Now) && !Client.Presentation.Npc &&
		Client.Session.State() == RenderedCoopState::Active))
	{
		return false;
	}
	auto Entered = Npc;
	Entered.State.Position[0] = 14.f;
	Passed &= Expect("the original birth can re-enter and delayed poses from its prior visit are discarded",
		Client.PoseRecord(Npc, 12, 8) &&
		Client.Deliver(CatchUpSpawn{Connection, 10, Barrier.BaselineId, 10, 10, 15, Entered}, EncodeCatchUpSpawn) &&
		Client.PoseRecord(Npc, 14, 8) && Client.Presentation.Npc == Entered);

	const auto Death = EncodeCatchUpSpawn({Connection, 11, Barrier.BaselineId, 11, 11, 17, Entered}, Bytes);
	if (!Death)
	{
		return false;
	}
	constexpr std::size_t Flags = Wire::EnvelopeHeaderSize + 21 + 49;
	Bytes[Kind] = 4;
	const auto DeathFrame = xr_span(Bytes).first(*Death);
	Passed &= Expect("a live stalker and a human record cannot carry a stalker death",
		!DecodeCatchUpCombatant(DeathFrame) &&
		!EncodeCatchUpCombatant({Connection, 11, Barrier.BaselineId, 11, 11, 17, Survivor({1}, First, 2),
			CatchUpCombatantChange::StalkerDeath}, RoundTrip));
	Bytes[Flags] = 1u << 3;
	auto Corpse = Entered;
	Corpse.State.Flags = Wire::SnapshotStalkerDead;
	const auto DecodedDeath = DecodeCatchUpCombatant(DeathFrame);
	const auto EncodedDeath = DecodedDeath ? EncodeCatchUpCombatant(*DecodedDeath, RoundTrip) : std::nullopt;
	Passed &= Expect("the reliable death frame round-trips without decoding as a spawn",
		DecodedDeath && DecodedDeath->Change == CatchUpCombatantChange::StalkerDeath && EncodedDeath &&
		!DecodeCatchUpSpawn(DeathFrame) && std::ranges::equal(DeathFrame, xr_span(RoundTrip).first(*EncodedDeath)));
	const auto Updates = Client.Presentation.NpcPoseUpdates;
	Passed &= Expect("reliable death updates the current body exactly once and fences older live poses",
		Client.Session.Receive(DeathFrame, ++Client.Now) && Client.Presentation.Npc == Corpse &&
		Client.Session.Receive(DeathFrame, ++Client.Now) && Client.PoseRecord(Npc, 16, 10) &&
		Client.Presentation.Npc == Corpse && Client.Presentation.NpcPoseUpdates == Updates + 1 &&
		Client.Session.State() == RenderedCoopState::Active);
	return Passed;
}

class PresentationBackend final : public ICoopReplicaPresentation
{
public:
	bool CanPresent(const Wire::CombatantSnapshot& Record, bool) noexcept override
	{
		return Wire::GetPublicCombatantState(Record).Body != InvalidPose;
	}

	bool SpawnPresentation(const Wire::CombatantSnapshot& Record) noexcept override
	{
		if (Wire::GetPublicCombatantState(Record).Body == Refused)
		{
			return false;
		}
		Bodies.push_back(Record);
		return true;
	}

	bool ApplyPresentation(const Wire::CombatantSnapshot& Record) noexcept override
	{
		const auto Body = Wire::GetPublicCombatantState(Record).Body;
		const auto Entry = std::ranges::find(Bodies, Body, [](const auto& Item) { return Wire::GetPublicCombatantState(Item).Body; });
		if (Entry == Bodies.end())
		{
			return false;
		}
		*Entry = Record;
		++Applied;
		return true;
	}

	bool RetirePresentation(EntityRef Body, CoopReplicaKind Kind) noexcept override
	{
		Retired = Kind;
		return std::erase_if(Bodies, [&](const auto& Item) { return Wire::GetPublicCombatantState(Item).Body == Body; }) == 1;
	}

	std::vector<Wire::CombatantSnapshot> Bodies;
	EntityRef Refused;
	EntityRef InvalidPose;
	std::optional<CoopReplicaKind> Retired;
	u32 Applied = 0;
};

bool CheckMixedPresentationRoster()
{
	PresentationBackend Backend;
	CoopPresentationRoster Roster(Backend);
	constexpr EntityRef NpcBody{40, 4, 1};
	auto Npc = Stalker(NpcBody, 8.f);
	Npc.AnimationProfileId = 9999;
	Npc.State.Participant = CoopNpcParticipant(NpcBody.ObjectId);
	const xr_array<Wire::CombatantSnapshot, 2> Mixed{Survivor({1}, First, 2), Npc};
	if (!Expect("an unknown stalker animation profile preserves the survivor and stalker presentation slots",
		Roster.ApplyRoster(Mixed, true) && std::ranges::equal(Backend.Bodies, Mixed)))
	{
		return false;
	}

	Backend.InvalidPose = NpcBody;
	bool Passed = Expect("a bad member of a repeated roster is rejected before applying any poses",
		!Roster.ApplyRoster(Mixed, false) && Backend.Applied == 0);
	Backend.InvalidPose = {};
	Passed &= Expect("a complete mixed barrier updates both existing presentation kinds",
		Roster.ApplyRoster(Mixed, false) && Backend.Applied == Mixed.size());
	Passed &= Expect("a survivor update cannot target the stalker's presentation slot",
		!Roster.ApplyPose(Survivor(Npc.State.Participant, NpcBody, 8)) && Backend.Applied == Mixed.size());
	auto Conflicting = Npc;
	Conflicting.State.Body.ObjectId = 41;
	Conflicting.State.Participant = {1};
	Passed &= Expect("a different object cannot claim a participant that already has a presentation",
		!Roster.Spawn(Conflicting));
	Conflicting = Npc;
	++Conflicting.State.Body.Generation;
	Passed &= Expect("a replacement cannot reuse the object slot before the old presentation retires",
		!Roster.Spawn(Conflicting));
	Passed &= Expect("visibility exit releases only the stalker slot and allows the same life to return",
		Roster.Retire(NpcBody) && Backend.Retired == CoopReplicaKind::Stalker && Backend.Bodies.size() == 1 &&
		Roster.Spawn(Npc) && std::ranges::equal(Backend.Bodies, Mixed));

	PresentationBackend RollbackBackend;
	RollbackBackend.Refused = NpcBody;
	CoopPresentationRoster Transaction(RollbackBackend);
	Passed &= Expect("a failed stalker spawn rolls back earlier models and allows baseline retry",
		!Transaction.ApplyRoster(Mixed, true) && RollbackBackend.Bodies.empty());
	RollbackBackend.Refused = {};
	Passed &= Expect("baseline retry installs both records once",
		Transaction.ApplyRoster(Mixed, true) && std::ranges::equal(RollbackBackend.Bodies, Mixed));
	RollbackBackend.Bodies.clear();
	Transaction.Clear();
	Passed &= Expect("a new map can use the same object and generation with a clean presentation roster",
		Transaction.ApplyRoster(Mixed, true) && std::ranges::equal(RollbackBackend.Bodies, Mixed));

	PresentationBackend RejectSurvivor;
	RejectSurvivor.Refused = First;
	CoopPresentationRoster ReverseTransaction(RejectSurvivor);
	const xr_array Reversed{Mixed[1], Mixed[0]};
	Passed &= Expect("rollback releases an already spawned stalker when a later survivor spawn fails",
		!ReverseTransaction.ApplyRoster(Reversed, true) && RejectSurvivor.Retired == CoopReplicaKind::Stalker &&
		RejectSurvivor.Bodies.empty());
	return Passed;
}

bool CheckMutantPresentationKind()
{
	PresentationBackend Backend;
	CoopPresentationRoster Roster(Backend);
	constexpr EntityRef Body{40, 4, 1};
	auto Creature = Mutant(Body);
	auto Npc = Stalker(Body, 8.f);
	Npc.State.Participant = Creature.State.Participant;
	if (!Expect("the roster assigns a presentation slot to the mutant", Roster.Spawn(Creature)))
	{
		return false;
	}
	bool Passed = Expect("a stalker pose cannot use the mutant's slot even with the same body reference",
		!Roster.ApplyPose(Npc) && Backend.Applied == 0);
	Creature.BodyRoll = 400;
	Passed &= Expect("a mutant can update its own slot",
		Roster.ApplyPose(Creature) && Backend.Applied == 1 && Backend.Bodies[0] == Wire::CombatantSnapshot{Creature});
	Passed &= Expect("a retire request reaches the backend as a mutant",
		Roster.Retire(Body) && Backend.Retired == CoopReplicaKind::Mutant && Backend.Bodies.empty());

	const xr_array<Wire::CombatantSnapshot, 2> Mixed{Creature, Survivor({1}, First, 2)};
	Backend.Refused = First;
	Passed &= Expect("an unsuccessful survivor initialization retires the earlier mutant from the mixed baseline",
		!Roster.ApplyRoster(Mixed, true) && Backend.Retired == CoopReplicaKind::Mutant && Backend.Bodies.empty());
	Backend.Refused = {};
	Passed &= Expect("retrying the mixed initial baseline installs one survivor and one mutant",
		Roster.ApplyRoster(Mixed, true) && std::ranges::equal(Backend.Bodies, Mixed));
	return Passed;
}

bool CheckStalkerMotionSelection()
{
	auto Npc = Stalker({40, 4, 1}, 8.f);
	Npc.Locomotion = {2, 400, 10};
	Npc.Action = {3, 500, 11};
	const auto Lookup = [](StalkerMotionChannel Channel, u16 Semantic) -> std::optional<int> {
		switch (Channel)
		{
		case StalkerMotionChannel::Action: return Semantic == 3 ? std::optional(1) : std::nullopt;
		case StalkerMotionChannel::Locomotion: return Semantic == 2 ? std::optional(2) : std::nullopt;
		case StalkerMotionChannel::Idle: return 3;
		case StalkerMotionChannel::CrouchIdle: return 5;
		case StalkerMotionChannel::Death: return 4;
		}
		return {};
	};
	const auto Action = SelectCoopStalkerMotion(Npc, Lookup);
	bool Passed = Expect("an authored action takes priority and uses the reported phase", Action.Motion == 1 && Action.Phase == 500);
	Passed &= Expect("normalized phase spans the entire authored cycle",
		CoopStalkerPhaseFraction(0) == 0.f && CoopStalkerPhaseFraction(65535) == 1.f &&
		CoopStalkerPhaseFraction(32768) > .5f && CoopStalkerPhaseFraction(32767) < .5f);
	Npc.Action.SemanticId = 5;
	const auto Moving = SelectCoopStalkerMotion(Npc, Lookup);
	Passed &= Expect("an unsupported action falls back to the authored locomotion and its own phase",
		Moving.Motion == 2 && Moving.Phase == 400);
	Npc.Locomotion = {};
	const auto Idle = SelectCoopStalkerMotion(Npc, Lookup);
	Passed &= Expect("an unsupported motion uses the authored idle pose", Idle.Motion == 3 && Idle.Phase == 0);
	Npc.State.Stance = Wire::SnapshotStance::Crouched;
	const auto Crouch = SelectCoopStalkerMotion(Npc, Lookup);
	Passed &= Expect("a crouched stalker with no active motion uses the authored crouch pose", Crouch.Motion == 5 && Crouch.Phase == 0);
	const auto Missing = SelectCoopStalkerMotion(Npc, [](StalkerMotionChannel, u16) -> std::optional<int> { return {}; });
	Passed &= Expect("an unknown animation profile can leave the model in a static pose", !Missing.Motion);

	Npc.State.Flags = Wire::SnapshotStalkerDead;
	Npc.Action.SemanticId = 3;
	const auto Dead = SelectCoopStalkerMotion(Npc, Lookup);
	Passed &= Expect("a corpse uses the terminal authored death pose instead of its previous action", Dead.Motion == 4 && Dead.Phase == 65535);
	const auto DeadMissing = SelectCoopStalkerMotion(Npc, [&](StalkerMotionChannel Channel, u16 Semantic) -> std::optional<int> {
		return Channel == StalkerMotionChannel::Death ? std::nullopt : Lookup(Channel, Semantic);
	});
	Passed &= Expect("a model without an authored death pose never presents a living action after death", !DeadMissing.Motion);
	return Passed;
}

bool CheckMutantVisualPlan()
{
	auto Npc = Mutant({40, 4, 1});
	Npc.State.BodyYaw = 49152;
	Npc.BodyPitch = 8192;
	Npc.BodyRoll = -16384;
	Npc.State.AimYaw = 32768;
	Npc.State.AimPitch = -8192;
	const auto Visible = PlanCoopMutantVisual(Npc);
	constexpr f32 DegreesToRadians = std::numbers::pi_v<f32> / 180.f;
	bool Passed = Expect("a visible mutant uses its body mesh and all three committed body angles",
		Visible.Mesh == CoopMutantMesh::Body && std::abs(Visible.Orientation[0] - 90.f * DegreesToRadians) < .00001f &&
		std::abs(Visible.Orientation[1] + 45.f * DegreesToRadians) < .00001f &&
		std::abs(Visible.Orientation[2] + 90.f * DegreesToRadians) < .00001f);

	Npc.State.Flags = static_cast<u8>(Wire::SnapshotMutantVisibility::Cloaked) | Wire::SnapshotAirborne;
	const auto Cloaked = PlanCoopMutantVisual(Npc);
	Passed &= Expect("a cloaked mutant selects only its authored cloak mesh", Cloaked.Mesh == CoopMutantMesh::Cloaked &&
		Cloaked.Orientation == Visible.Orientation);
	Npc.State.Flags = static_cast<u8>(Wire::SnapshotMutantVisibility::Hidden);
	Passed &= Expect("a hidden mutant has no submitted mesh", PlanCoopMutantVisual(Npc).Mesh == CoopMutantMesh::None);
	Npc.State.Flags = Wire::SnapshotMutantDead;
	Passed &= Expect("a corpse uses its ordinary body profile", PlanCoopMutantVisual(Npc).Mesh == CoopMutantMesh::Body);

	const auto Lookup = [](StalkerMotionChannel Channel, u16 Semantic) -> std::optional<int> {
		switch (Channel)
		{
		case StalkerMotionChannel::Action: return Semantic == 3 ? std::optional(1) : std::nullopt;
		case StalkerMotionChannel::Locomotion: return Semantic == 2 ? std::optional(2) : std::nullopt;
		case StalkerMotionChannel::Idle: return 3;
		case StalkerMotionChannel::Death: return 4;
		case StalkerMotionChannel::CrouchIdle: return {};
		}
		return {};
	};
	Npc.State.Flags = 0;
	Npc.Locomotion = {2, 400, 10};
	Npc.Action = {3, 500, 11};
	const auto Action = SelectCoopMutantMotion(Npc, Lookup);
	Passed &= Expect("the authored mutant action plays at the reported phase", Action.Motion == 1 && Action.Phase == 500);
	Npc.Action.SemanticId = 5;
	const auto Movement = SelectCoopMutantMotion(Npc, Lookup);
	Passed &= Expect("a missing mutant action falls back to the locomotion phase", Movement.Motion == 2 && Movement.Phase == 400);
	Npc.Locomotion = {};
	const auto Idle = SelectCoopMutantMotion(Npc, Lookup);
	Passed &= Expect("an unmapped live mutant uses its authored idle", Idle.Motion == 3 && Idle.Phase == 0);
	Npc.State.Flags = Wire::SnapshotMutantDead;
	Npc.Action.SemanticId = 3;
	const auto Death = SelectCoopMutantMotion(Npc, Lookup);
	Passed &= Expect("a late or newly dead mutant uses the end of its death pose", Death.Motion == 4 && Death.Phase == 65535);
	const auto Missing = SelectCoopMutantMotion(Npc, [&](StalkerMotionChannel Channel, u16 Semantic) -> std::optional<int> {
		return Channel == StalkerMotionChannel::Death ? std::nullopt : Lookup(Channel, Semantic);
	});
	return Expect("a missing death cycle cannot fall back to a live pose", !Missing.Motion) && Passed;
}

bool CheckStalkerCannotOwnControls()
{
	Fixture Client;
	auto Npc = Stalker(First, 8.f);
	Npc.State.Participant = {1};
	const Wire::CombatantSnapshot Record = Npc;
	xr_array<u8, MaxCombatantBaselineBytes> Bytes;
	const auto Manifest = EncodeCombatantBaseline({Barrier.BaselineId, 10, Barrier.EventWatermark}, xr_span(&Record, 1), Bytes);
	return Expect("a stalker matching the controlled participant and body cannot stand in for the survivor",
		Manifest && Client.Load() && Client.Deliver(Wire::BaselineBegin{Connection, 1, *Manifest}, Wire::EncodeBaselineBegin) &&
		Client.Deliver(Wire::BaselineChunk{Connection, 2, Barrier.BaselineId, 0, xr_span(Bytes).first(Manifest->ByteCount)},
			Wire::EncodeBaselineChunk) &&
		!Client.Deliver(Wire::BaselineEnd{Connection, 3, Barrier.BaselineId}, Wire::EncodeBaselineEnd) &&
		Client.Presentation.Baselines == 0 && !Client.Presentation.Bound);
}

bool CheckAssignmentIsDeferred()
{
	Fixture Client;
	return Expect("receipt queues the assignment without opening a native level in the packet callback",
		Client.Start() && Client.Assign() && Client.Session.HasPendingMap() && Client.Presentation.Opens == 0 &&
		!Client.Session.HasMap() && Client.Session.PumpOutput(Client.Packets, ++Client.Now) && Client.Packets.Count == 1 &&
		Client.Mount(Connection));
}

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
bool CheckReplacement()
{
	Fixture Client;
	if (!Expect("the source starts with a bound actor and one hello", Client.Load() && Client.Ready() && Client.Packets.Hellos == 1))
	{
		return false;
	}
	const CapturedActorInput SourceInput{Assignment, {0, 11, 127, 0, 0, 0, 0}};
	const CapturedActorInput NewInput{DestinationAssignment, SourceInput.Command};
	const u32 Before = Client.Packets.Count;
	bool Passed = Expect("foreign worlds, foreign profiles, stale epochs and stale leases cannot replace a live map",
		Client.Assign({46, 7, 10}, DestinationLease) && Client.Assign(Destination, DestinationLease, "mp_destination", 2) &&
		Client.Assign({45, 7, 8}, DestinationLease) && Client.Assign(Destination, Lease) && Client.Assign() &&
		!Client.Session.HasPendingMap() && Client.Presentation.Closes == 0 && Client.Presentation.Bound);
	Passed &= Expect("no map mutation or input occurs in the packet callback for a replacement",
		Client.Assign(Destination, DestinationLease, "mp_destination") && Client.Session.HasPendingMap() &&
		Client.Session.SendInput(Client.Packets, SourceInput) && Client.Session.SendInput(Client.Packets, NewInput) &&
		Client.Pose(First, 19, Barrier.EventWatermark, 42) && Client.Presentation.Bodies[0] &&
		Client.Presentation.Bodies[0]->Position[0] == 2 &&
		Client.Presentation.Closes == 0 && Client.Packets.Count == Before);
	Client.Presentation.ExpectedMap = "mp_destination";
	Client.Presentation.ExpectedAssignment = DestinationAssignment;
	Passed &= Expect("the replacement opens after the source closes and needs its own readiness barrier",
		Client.Mount(Destination) && Client.Presentation.Closes == 1 && Client.Presentation.Opens == 2 &&
		!Client.Presentation.Bound && Client.Confirm() && !Client.Presentation.Bound &&
		Client.Session.SendInput(Client.Packets, NewInput) && Client.Packets.Count == Before + 1);
	Passed &= Expect("the destination baseline may reuse the source's body, baseline ID and ticks",
		Client.Ready(Destination) && Client.Presentation.Binds == 2 && Client.Presentation.Baselines == 2 &&
		Client.Session.SendInput(Client.Packets, SourceInput) && Client.Packets.Count == Before + 2 &&
		Client.Session.SendInput(Client.Packets, NewInput) && Wire::PlayerInput::Decode(Client.Packets.LastPacket()) &&
		Client.Pose(First, 45, Barrier.EventWatermark, 42) && Client.Presentation.Bodies[0] &&
		Client.Presentation.Bodies[0]->Position[0] == 2 &&
		Client.Pose(First, 13, Barrier.EventWatermark, 10, Destination) && Client.Presentation.Bodies[0] &&
		Client.Presentation.Bodies[0]->Position[0] == 10);
	Client.Presentation.ExpectedMap = "mp_source";
	Client.Presentation.ExpectedAssignment = {Return, ReturnLease, First};
	Passed &= Expect("returning opens a third scope on the original connection without another hello",
		Client.Assign(Return, ReturnLease) && Client.Mount(Return) && Client.Ready(Return) && Client.Packets.Hellos == 1 &&
		Client.Presentation.Closes == 2 && Client.Presentation.Opens == 3 && Client.Presentation.Binds == 3);
	return Passed;
}

bool CheckReplacementFailure()
{
	Fixture Failure;
	if (!Expect("the source is live before simulating a failed destination", Failure.Load() && Failure.Ready()))
	{
		return false;
	}
	const u32 Before = Failure.Packets.Count;
	Failure.Presentation.ExpectedMap = "mp_destination";
	Failure.Presentation.CanOpen = false;
	bool Passed = Expect("a failed destination closes the source once and produces no map-loaded acknowledgement",
		Failure.Assign(Destination, DestinationLease, "mp_destination") && !Failure.Session.LoadPendingMap(++Failure.Now) &&
		Failure.Session.State() == RenderedCoopState::Failed && !Failure.Session.HasMap() &&
		!Failure.Presentation.Bound && Failure.Presentation.Closes == 1 && Failure.Presentation.Opens == 2 &&
		Failure.Packets.Count == Before);
	Failure.Session.Close();
	Passed &= Expect("closing after the mount failure does not release the source again", Failure.Presentation.Closes == 1);
	Fixture Cancelled;
	Passed &= Expect("cancellation between receipt and mount releases the source without opening the destination",
		Cancelled.Load() && Cancelled.Ready() && Cancelled.Assign(Destination, DestinationLease, "mp_destination"));
	Cancelled.Session.Close();
	Passed &= Expect("a cancelled assignment cannot reopen a world from a late loading callback",
		!Cancelled.Session.HasPendingMap() && !Cancelled.Session.LoadPendingMap(++Cancelled.Now) &&
		Cancelled.Presentation.Opens == 1 && Cancelled.Presentation.Closes == 1);
	return Passed;
}

bool CheckJoinOptions()
{
	const auto Join = ParseRenderedCoopJoin("coop/192.168.10.4:5445/0102030405060708090a0b0c0d0e0f10");
	bool Passed = Expect("join command parses the direct IPv4 address, port and run key",
		Join && Join->IPv4 == 0xc0a80a04 && Join->Port == 5445 && Join->Key.front() == 1 && Join->Key.back() == 16);
	const auto Pinned = ParseRenderedCoopJoin("coop/192.168.10.4:5445/0102030405060708090a0b0c0d0e0f10/"
		"AbCdEF012345678900112233445566778899aabbccddeeff1020304050607080");
	Passed &= Expect("the optional content ID preserves the full digest and accepts either hex case",
		Join && Join->Content == Wire::CompatibilityId{} && Pinned && Pinned->Content == Wire::CompatibilityId{
			0xab, 0xcd, 0xef, 0x01, 0x23, 0x45, 0x67, 0x89, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
			0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80});
	for (const xr_string_view Invalid : {"coop/127.0.0.1:0/0102030405060708090a0b0c0d0e0f10",
		"coop/256.0.0.1:5445/0102030405060708090a0b0c0d0e0f10",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0fxx",
		"coop/127.0.0.1:5445/00000000000000000000000000000000",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0f10/",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0f10/name=test",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0f10/"
		"0000000000000000000000000000000000000000000000000000000000000000",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0f10/"
		"xc00000000000000000000000000000000000000000000000000000000000000",
		"coop/127.0.0.1:5445/0102030405060708090a0b0c0d0e0f10/"
		"ab00000000000000000000000000000000000000000000000000000000000000/extra"})
	{
		Passed &= Expect("invalid endpoints, keys and extra options are rejected", !ParseRenderedCoopJoin(Invalid));
	}
	return Passed;
}

bool CheckOwnerHealth()
{
	Fixture Client;
	const Wire::CoopPlayerHealth Sample{Connection, 2, First, Barrier.SnapshotTick, .75f};
	const auto Deliver = [&](Wire::CoopPlayerHealth Value) {
		return Client.Deliver(Value, Wire::EncodeCoopPlayerHealth);
	};
	bool Passed = Expect("health in the live scope cannot arrive before the readiness barrier",
		Client.Load() && Deliver(Sample) && !Client.Session.OwnHealth() && Client.Ready());
	auto Old = Sample;
	--Old.Tick;
	Passed &= Expect("health older than the barrier does not become the initial view",
		Deliver(Old) && !Client.Session.OwnHealth());
	Passed &= Expect("the first health at the barrier tick is accepted",
		Deliver(Sample) && Client.Session.OwnHealth() == .75f);
	auto New = Sample;
	New.Tick += 2;
	New.MessageSequence += 2;
	New.Value = .25f;
	Passed &= Expect("a lost update does not stop newer health from replacing the last value",
		Deliver(New) && Client.Session.OwnHealth() == .25f);
	Old = New;
	++Old.MessageSequence;
	Old.Value = 1.f;
	Passed &= Expect("a duplicate tick and a reordered sample cannot roll back health",
		Deliver(Old) && Deliver(Sample) && Client.Session.OwnHealth() == .25f);
	Old.Tick += 3;
	Old.Body = {First.ObjectId, First.Generation + 1, First.LifeId};
	Passed &= Expect("the correct object number in another generation is not the owning body",
		Deliver(Old) && Client.Session.OwnHealth() == .25f);
	Old.Body = Second;
	Passed &= Expect("another player's health is ignored even on the current connection",
		Deliver(Old) && Client.Session.OwnHealth() == .25f);

	Client.Presentation.ExpectedMap = "mp_destination";
	Client.Presentation.ExpectedAssignment = DestinationAssignment;
	Passed &= Expect("changing assignment hides the source value immediately",
		Client.Assign(Destination, DestinationLease, "mp_destination") && !Client.Session.OwnHealth() &&
		Client.Mount(Destination) && Client.Ready(Destination));
	Passed &= Expect("an old map's packet cannot seed the new assignment even with the same body reference",
		Deliver(New) && !Client.Session.OwnHealth());
	auto DestinationSample = Sample;
	DestinationSample.Identity = Destination;
	DestinationSample.Value = 0.f;
	Passed &= Expect("the destination can start at an earlier tick and zero health is observable",
		Deliver(DestinationSample) && Client.Session.OwnHealth() == 0.f);
	Client.Session.Close();
	Passed &= Expect("closing removes the owner display state", !Client.Session.OwnHealth());
	return Passed;
}

bool CheckHealthWire()
{
	Wire::CoopPlayerHealth Message{Connection, 4, First, 0, .5f};
	xr_array<u8, Wire::CoopPlayerHealthFrameSize> Bytes;
	const auto Size = Wire::EncodeCoopPlayerHealth(Message, Bytes);
	bool Passed = Expect("owner health preserves its assignment, body, tick zero, and value",
		Size == Bytes.size() && Wire::DecodeCoopPlayerHealth(Bytes) == Message);
	Passed &= Expect("truncated health frames are rejected", !Wire::DecodeCoopPlayerHealth(xr_span(Bytes).first(Bytes.size() - 1)));
	auto Corrupt = Bytes;
	Corrupt[Corrupt.size() - 2] = 0xc0;
	Corrupt.back() = 0x7f; // IEEE quiet NaN in little-endian order.
	Passed &= Expect("the client rejects malformed health from the wire", !Wire::DecodeCoopPlayerHealth(Corrupt));
	Message.Value = 1.01f;
	Passed &= Expect("out-of-range health cannot be encoded", !Wire::EncodeCoopPlayerHealth(Message, Bytes));
	Message.Value = .5f;
	Message.Body.Generation = 0;
	Passed &= Expect("unbound body references cannot carry health", !Wire::EncodeCoopPlayerHealth(Message, Bytes));
	return Passed;
}

bool CheckOwnerConditions()
{
	Fixture Client;
	constexpr SurvivorConditions Initial{.125f, .25f, .5f, .75f};
	constexpr SurvivorConditions Updated{.25f, .5f, .75f, .875f};
	Wire::CoopPlayerConditions Sample{Connection, 2, First, Barrier.SnapshotTick, Initial};
	const auto Deliver = [&](Wire::CoopPlayerConditions Value) {
		return Client.Deliver(Value, Wire::EncodeCoopPlayerConditions);
	};
	bool Passed = Expect("conditions stay hidden during join and can arrive separately from health once ready",
		Client.Load() && Deliver(Sample) && !Client.Session.OwnConditions() && Client.Ready() &&
		Deliver(Sample) && Client.Session.OwnConditions() == Initial && !Client.Session.OwnHealth());
	Passed &= Expect("health and conditions from the same tick do not suppress each other",
		Client.Deliver(Wire::CoopPlayerHealth{Connection, 3, First, Sample.Tick, .5f}, Wire::EncodeCoopPlayerHealth) &&
		Client.Session.OwnHealth() == .5f && Client.Session.OwnConditions() == Initial);
	const auto Earlier = Sample;
	Sample.Tick += 2;
	Sample.MessageSequence += 2;
	Sample.Value = Updated;
	auto Duplicate = Sample;
	++Duplicate.MessageSequence;
	Duplicate.Value = Initial;
	Passed &= Expect("a new sample replaces a missed update and delayed or duplicate ticks cannot undo it",
		Deliver(Sample) && Deliver(Earlier) && Deliver(Duplicate) && Client.Session.OwnConditions() == Updated);
	auto Wrong = Sample;
	++Wrong.Tick;
	++Wrong.Body.Generation;
	Wrong.Value = {};
	Passed &= Expect("values from a replaced body generation are ignored",
		Deliver(Wrong) && Client.Session.OwnConditions() == Updated);

	Client.Presentation.ExpectedMap = "mp_destination";
	Client.Presentation.ExpectedAssignment = DestinationAssignment;
	Passed &= Expect("the old conditions stop displaying as soon as the assignment changes",
		Client.Assign(Destination, DestinationLease, "mp_destination") && !Client.Session.OwnConditions() &&
		Client.Mount(Destination) && Client.Ready(Destination));
	Passed &= Expect("a late source sample cannot restore the old conditions even if the body and tick match",
		Deliver(Sample) && !Client.Session.OwnConditions());
	auto DestinationSample = Earlier;
	DestinationSample.Identity = Destination;
	DestinationSample.Value = {};
	Passed &= Expect("the destination can supply a new all-zero sample",
		Deliver(DestinationSample) && Client.Session.OwnConditions() == SurvivorConditions{});
	Client.Session.Close();
	Passed &= Expect("closing removes the condition display", !Client.Session.OwnConditions());
	return Passed;
}

bool CheckConditionWire()
{
	Wire::CoopPlayerConditions Message{Connection, 4, First, 0, {.125f, .25f, .5f, .75f}};
	xr_array<u8, Wire::CoopPlayerConditionsFrameSize> Bytes;
	const auto Size = Wire::EncodeCoopPlayerConditions(Message, Bytes);
	bool Passed = Expect("the condition frame round-trips four distinct values and a tick of zero",
		Size == Bytes.size() && Wire::DecodeCoopPlayerConditions(Bytes) == Message);
	Passed &= Expect("the existing health decoder does not consume conditions and truncated condition frames are rejected",
		!Wire::DecodeCoopPlayerHealth(Bytes) &&
		!Wire::DecodeCoopPlayerConditions(xr_span(Bytes).first(Bytes.size() - 1)));
	auto Corrupt = Bytes;
	Corrupt.back() = 0xbf;
	Passed &= Expect("the decoder rejects a negative thirst value from the wire", !Wire::DecodeCoopPlayerConditions(Corrupt));
	Message.Value.Satiety = 1.01f;
	Passed &= Expect("the encoder rejects an out-of-range condition", !Wire::EncodeCoopPlayerConditions(Message, Bytes));
	return Passed;
}

bool CheckEquipmentWire()
{
	Wire::CoopPlayerEquipment Message{Connection, 4, First, 0,
		{2, EquippedFirearmState{14, 0x100000007ull, *EquipmentSection::Parse("wpn_pm"), 6, 1, 0xfedcba98}}};
	xr_array<u8, Wire::CoopPlayerEquipmentFrameSize> Bytes;
	const auto Size = Wire::EncodeCoopPlayerEquipment(Message, Bytes);
	bool Passed = Expect("a weapon's full birth ID, active slot, section and all ammo counts round-trip",
		Size == Bytes.size() && Wire::DecodeCoopPlayerEquipment(Bytes) == Message);
	Passed &= Expect("a truncated equipment frame is rejected",
		!Wire::DecodeCoopPlayerEquipment(xr_span(Bytes).first(Bytes.size() - 1)));
	auto TrailingGarbage = Bytes;
	TrailingGarbage.back() = 'x';
	Passed &= Expect("name padding must be zero", !Wire::DecodeCoopPlayerEquipment(TrailingGarbage));
	Message.Value.Firearm->ReserveRounds = 0;
	Passed &= Expect("an equipped weapon can report an exhausted reserve",
		Wire::EncodeCoopPlayerEquipment(Message, Bytes).has_value() && Wire::DecodeCoopPlayerEquipment(Bytes) == Message);
	Message.Value.ActiveSlot = 0;
	Passed &= Expect("a holstered snapshot cannot contain a weapon", !Wire::EncodeCoopPlayerEquipment(Message, Bytes));
	Message.Value.ActiveSlot = 2;
	Message.Value.Firearm->ObjectId = Message.Body.ObjectId;
	Passed &= Expect("the owner's body cannot be its own weapon", !Wire::EncodeCoopPlayerEquipment(Message, Bytes));
	Message.Value.Firearm.reset();
	Passed &= Expect("a non-firearm slot is distinct from holstering",
		Wire::EncodeCoopPlayerEquipment(Message, Bytes).has_value() && Wire::DecodeCoopPlayerEquipment(Bytes) == Message);
	return Passed;
}

bool CheckPublicWeaponProfiles()
{
	const auto Rifle = *EquipmentSection::Parse("wpn_ak74");
	const auto Pistol = *EquipmentSection::Parse("wpn_pm");
	const auto CollisionA = *EquipmentSection::Parse("wpn_1c1c8q8");
	const auto CollisionB = *EquipmentSection::Parse("wpn_1nacrbl");
	const xr_array Catalog{Rifle, Pistol, CollisionA, CollisionB};
	const auto Resolve = [&](u32 Profile) {
		return FindCoopWeaponSection(Profile, Catalog, [](const auto& Section) { return std::optional(Section); });
	};
	bool Passed = Expect("weapon profile IDs are stable and unknown or ambiguous IDs have no local section",
		CoopWeaponProfileId(Rifle) == 2046944162u && CoopWeaponProfileId(Pistol) == 4052507450u &&
		Resolve(CoopWeaponProfileId(Rifle)) == Rifle && Resolve(CoopWeaponProfileId(Pistol)) == Pistol &&
		!Resolve(0) && !Resolve(1) && CoopWeaponProfileId(CollisionA) == CoopWeaponProfileId(CollisionB) &&
		!Resolve(CoopWeaponProfileId(CollisionA)));

	Fixture Client;
	const u32 Tick = Barrier.SnapshotTick + 1;
	const auto Profile = [&] {
		const auto& Body = Client.Presentation.Bodies.front();
		return Body ? Body->WeaponProfileId : u32(-1);
	};
	Passed &= Expect("the accepted pose equips a profile without delivering private equipment",
		Client.Load() && Client.Ready() && Client.Pose(First, Tick, Barrier.EventWatermark, 2.f, Connection, CoopWeaponProfileId(Rifle)) &&
		Profile() == CoopWeaponProfileId(Rifle) && !Client.Session.OwnEquipment());
	Passed &= Expect("a newer pose replaces the weapon on the same actor body",
		Client.Pose(First, Tick + 1, Barrier.EventWatermark, 3.f, Connection, CoopWeaponProfileId(Pistol)) &&
		Profile() == CoopWeaponProfileId(Pistol));
	Passed &= Expect("a holster wins over late armed poses from the same body",
		Client.Pose(First, Tick + 3, Barrier.EventWatermark, 3.f) &&
		Client.Pose(First, Tick + 2, Barrier.EventWatermark, 3.f, Connection, CoopWeaponProfileId(Rifle)) &&
		Profile() == 0);

	Client.Presentation.ExpectedMap = "mp_destination";
	Client.Presentation.ExpectedAssignment = DestinationAssignment;
	Passed &= Expect("a source weapon cannot reappear on a reused body after map replacement",
		Client.Assign(Destination, DestinationLease, "mp_destination") && Client.Mount(Destination) && Client.Ready(Destination) &&
		Client.Pose(First, Tick + 4, Barrier.EventWatermark, 4.f, Connection, CoopWeaponProfileId(Rifle)) && Profile() == 0);
	return Passed;
}

bool CheckOwnerEquipment()
{
	Fixture Client;
	const SurvivorEquipment Armed{2, EquippedFirearmState{14, 41, *EquipmentSection::Parse("wpn_pm"), 6, 1, 4}};
	const Wire::CoopPlayerEquipment BeforeFire{Connection, 2, First, Barrier.SnapshotTick, Armed};
	const auto Deliver = [&](Wire::CoopPlayerEquipment Frame) { return Client.Deliver(Frame, Wire::EncodeCoopPlayerEquipment); };
	bool Passed = Expect("equipment waits for the current owner's readiness barrier",
		Client.Load() && Deliver(BeforeFire) && !Client.Session.OwnEquipment() && Client.Ready() &&
		Deliver(BeforeFire) && Client.Session.OwnEquipment() == Armed);
	auto Fired = BeforeFire;
	++Fired.Tick;
	++Fired.MessageSequence;
	Fired.Value.Firearm->Chamber = 0;
	Passed &= Expect("a committed shot changes loaded ammo, and delayed updates cannot refill it",
		Deliver(Fired) && Deliver(BeforeFire) && Client.Session.OwnEquipment() == Fired.Value);

	auto ReserveChanged = Fired;
	++ReserveChanged.Tick;
	++ReserveChanged.MessageSequence;
	ReserveChanged.Value.Firearm->ReserveRounds = 3;
	Passed &= Expect("a newer reserve-only change wins over a delayed snapshot with the same loaded count",
		Deliver(ReserveChanged) && Deliver(Fired) && Client.Session.OwnEquipment() == ReserveChanged.Value);

	auto Reloaded = ReserveChanged;
	++Reloaded.Tick;
	++Reloaded.MessageSequence;
	Reloaded.Value.Firearm->Magazine = 8;
	Reloaded.Value.Firearm->Chamber = 1;
	Reloaded.Value.Firearm->ReserveRounds = 0;
	Passed &= Expect("loaded rounds and exhausted reserve arrive together in one complete sample",
		Deliver(Reloaded) && Client.Session.OwnEquipment() == Reloaded.Value &&
		Client.Session.OwnEquipment()->Firearm->LoadedRounds() == 9);

	auto Wrong = Reloaded;
	++Wrong.Tick;
	Wrong.Body = Second;
	Wrong.Value = {};
	Passed &= Expect("another body's equipment cannot clear the owner's readout",
		Deliver(Wrong) && Client.Session.OwnEquipment() == Reloaded.Value);

	auto Holstered = Reloaded;
	++Holstered.Tick;
	++Holstered.MessageSequence;
	Holstered.Value = {};
	Passed &= Expect("a holster clears the active slot even when a delayed firearm update follows",
		Deliver(Holstered) && Deliver(ReserveChanged) && Client.Session.OwnEquipment() == SurvivorEquipment{});

	Client.Presentation.ExpectedMap = "mp_destination";
	Client.Presentation.ExpectedAssignment = DestinationAssignment;
	Passed &= Expect("map replacement clears old gear and ignores source packets even with the same body reference",
		Client.Assign(Destination, DestinationLease, "mp_destination") && !Client.Session.OwnEquipment() &&
		Client.Mount(Destination) && Client.Ready(Destination) && Deliver(Fired) && !Client.Session.OwnEquipment());
	auto DestinationSample = BeforeFire;
	DestinationSample.Identity = Destination;
	++DestinationSample.Value.Firearm->Birth;
	DestinationSample.Value.Firearm->ReserveRounds = 12;
	Passed &= Expect("the destination can reuse the weapon object number with its own reserve and a lower tick",
		Deliver(DestinationSample) && Client.Session.OwnEquipment() == DestinationSample.Value);
	Client.Session.Close();
	Passed &= Expect("closing removes the equipment readout", !Client.Session.OwnEquipment());
	return Passed;
}

bool CheckOwnerInventory()
{
	Fixture Client;
	using Wire::OwnerInventoryPage;
	const OwnerInventoryItem Item{140, 0x100000004ull, *EquipmentSection::Parse("wpn_pm"), .625f, InventoryPlace::Ruck, 0, true};
	OwnerInventoryPage Start{Connection, 2, First, 7, Wire::OwnerInventoryPageCapacity + 1, 0};
	for (u16 Index = 0; Index < Wire::OwnerInventoryPageCapacity; ++Index)
	{
		Start.Records[Index] = Item;
		Start.Records[Index].ObjectId += Index;
	}
	OwnerInventoryPage End{Connection, 3, First, 7, Start.Total, Wire::OwnerInventoryPageCapacity};
	End.Records[0] = Item;
	End.Records[0].ObjectId += Wire::OwnerInventoryPageCapacity;
	const auto Deliver = [&](const OwnerInventoryPage& Page) { return Client.Deliver(Page, Wire::EncodeOwnerInventoryPage); };
	bool Passed = Expect("inventory pages cannot be staged before readiness or without their start",
		Client.Load() && Deliver(Start) && Client.Ready() && Deliver(End) && !Client.Session.OwnInventory());

	auto WrongBody = Start;
	WrongBody.Body = Second;
	Passed &= Expect("another body's page cannot start an inventory revision",
		Deliver(WrongBody) && Deliver(End) && !Client.Session.OwnInventory());

	Passed &= Expect("the owner sees the complete revision once, even when the first page repeats",
		Deliver(Start) && Deliver(Start) && !Client.Session.OwnInventory() && Deliver(End) &&
		Client.Session.OwnInventory() && Client.Session.OwnInventory()->Revision == 7 &&
		Client.Session.OwnInventory()->Items.size() == Start.Total && Client.Session.OwnInventory()->Items.front() == Item);

	auto Duplicate = End;
	Duplicate.Revision = 8;
	Duplicate.Records[0] = Item;
	Start.Revision = 8;
	Passed &= Expect("a duplicate item across pages cannot replace the last complete inventory",
		Deliver(Start) && Deliver(Duplicate) && Client.Session.OwnInventory() && Client.Session.OwnInventory()->Revision == 7);

	Start.Revision = 9;
	Client.Presentation.ExpectedMap = "mp_destination";
	Client.Presentation.ExpectedAssignment = DestinationAssignment;
	End.Revision = Start.Revision;
	Passed &= Expect("map travel drops the prior revision and its incomplete replacement",
		Deliver(Start) && Client.Assign(Destination, DestinationLease, "mp_destination") &&
		Client.Mount(Destination) && Client.Ready(Destination) && Deliver(End) && !Client.Session.OwnInventory());

	OwnerInventoryPage Empty{Destination, 2, First, 1, 0, 0};
	Passed &= Expect("an empty destination inventory can commit at a lower revision",
		Deliver(Empty) && Client.Session.OwnInventory() && Client.Session.OwnInventory()->Items.empty());
	return Passed;
}

bool CheckContentAdmission()
{
	Fixture Client;
	constexpr Wire::CompatibilityId Content{0x09};
	constexpr Wire::CompatibilityId ContentRules{'C', 'O', 'O', 'P', 4};
	constexpr auto Mismatch = Wire::AdmissionRejectReason::IncompatibleContent;
	bool Passed = Expect("the guest advertises exactly its selected content and requires a host with content checks",
		Client.Session.Start(Key, ++Client.Now, Content) && Client.Session.PumpOutput(Client.Packets, ++Client.Now));
	const auto Hello = Wire::DecodeClientHello(Client.Packets.LastPacket());
	Passed &= Expect("the identity in the hello reaches the wire", Hello && Hello->Content == Content && Hello->Rules == ContentRules);
	Passed &= Expect("a rejection for another hello does not fail admission or attach a diagnosis",
		Hello && Client.Deliver(Wire::AdmissionReject{Hello->MessageSequence + 1, Mismatch}, Wire::EncodeAdmissionReject) &&
		Client.Session.State() == RenderedCoopState::AwaitingAssignment && !Client.Session.Rejection());
	Passed &= Expect("the matching refusal keeps the reason available and prevents map or controls from opening",
		Hello && !Client.Deliver(Wire::AdmissionReject{Hello->MessageSequence, Mismatch}, Wire::EncodeAdmissionReject) &&
		Client.Session.State() == RenderedCoopState::Failed && Client.Session.Rejection() == Mismatch && Client.Assign() &&
		!Client.Session.HasPendingMap() && Client.Presentation.Opens == 0 && Client.Presentation.Binds == 0);
	return Passed;
}

bool CheckLoadingFailure()
{
	Fixture Unavailable;
	Unavailable.Presentation.CanOpen = false;
	bool Passed = Expect("map open failure closes cleanly before sending map-loaded",
		Unavailable.Start() && Unavailable.Assign() && !Unavailable.Session.LoadPendingMap(++Unavailable.Now) &&
		Unavailable.Presentation.Opens == 1 && Unavailable.Packets.Count == 1 &&
		Unavailable.Presentation.Closes == 0 && Unavailable.Session.State() == RenderedCoopState::Failed);
	Fixture Cancelled;
	Passed &= Expect("the loading client can be cancelled before it owns any map", Cancelled.Start());
	Cancelled.Session.Close();
	Passed &= Expect("late assignment after cancellation cannot reopen the map",
		Cancelled.Assign() && Cancelled.Presentation.Opens == 0 && Cancelled.Presentation.Closes == 0);
	Fixture Partial;
	Passed &= Expect("a protocol failure at receipt leaves native teardown to the session owner",
		Partial.Load() &&
		!Partial.Deliver(Wire::CatchUpDespawn{Connection, 10, Barrier.BaselineId, 10, 10, 15, {2}, Second}, Wire::EncodeCatchUpDespawn) &&
		Partial.Session.State() == RenderedCoopState::Failed && Partial.Presentation.Closes == 0);
	Partial.Session.Close();
	Passed &= Expect("closing after the protocol failure releases the loaded map before control binding",
		Partial.Presentation.Closes == 1 && Partial.Presentation.Binds == 0);
	return Passed;
}
}

bool CheckViewCues()
{
	Fixture Client;
	ViewCues Felt;
	(void)Felt.Record({*EffectorSection::Parse("controller_control_effector"), 1.f});
	(void)Felt.Record({*EffectorSection::Parse("pseudogiant_threaten_effector"), .5f});
	if (!Client.Load())
	{
		return false;
	}
	(void)Client.Cue(Felt);
	if (!Client.Baseline() || !Client.SendBarrier())
	{
		return false;
	}
	(void)Client.Cue(Felt);
	if (!Client.Session.PumpOutput(Client.Packets, ++Client.Now) || !Client.Confirm() || !Client.Presentation.Bound)
	{
		return false;
	}
	bool Passed = Expect("cues before the client takes control are not presented", Client.Presentation.Felt.empty());
	Passed &= Expect("the controlled body's cues are presented once, in order",
		Client.Cue(Felt) && Client.Presentation.Felt == std::vector<TestWorld::FeltCues>{{First, Felt}});
	Passed &= Expect("cues for another body or from another connection epoch are ignored",
		Client.Cue(Felt, Second) && Client.Cue(Felt, First, {45, 7, 8}) && Client.Presentation.Felt.size() == 1);
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeViewCues({Connection, 31, First, Felt}, Bytes);
	if (Size)
	{
		Bytes[Wire::EnvelopeHeaderSize + Wire::MinViewCuesPayloadSize + sizeof(u16)] = ' ';
	}
	Passed &= Expect("a malformed cue frame is ignored without failing the session",
		Size && Client.Session.Receive(xr_span(Bytes).first(*Size), ++Client.Now) && Client.Presentation.Felt.size() == 1 &&
		Client.Session.State() == RenderedCoopState::Active);
	Client.Session.Close();
	return Passed && Expect("a closed session presents no cues", Client.Cue(Felt) && Client.Presentation.Felt.size() == 1);
}

bool Run()
{
	bool Passed = CheckAssignmentIsDeferred();
	Passed &= CheckJoinAndLive();
	Passed &= CheckReplacement();
	Passed &= CheckReplacementFailure();
	Passed &= CheckLoadingFailure();
	Passed &= CheckJoinOptions();
	Passed &= CheckContentAdmission();
	Passed &= CheckHealthWire();
	Passed &= CheckOwnerHealth();
	Passed &= CheckConditionWire();
	Passed &= CheckOwnerConditions();
	Passed &= CheckEquipmentWire();
	Passed &= CheckOwnerEquipment();
	Passed &= CheckPublicWeaponProfiles();
	Passed &= CheckOwnerInventory();
	Passed &= CheckViewCues();
	Passed &= CheckStalkerSpawnWire();
	Passed &= CheckStalkerLifetime();
	Passed &= CheckStalkerVisibilityAndDeath();
	Passed &= CheckMutantCatchUpAndLive();
	Passed &= CheckMixedPresentationRoster();
	Passed &= CheckMutantPresentationKind();
	Passed &= CheckStalkerMotionSelection();
	Passed &= CheckMutantVisualPlan();
	Passed &= CheckStalkerCannotOwnControls();
	return Passed;
}
}
