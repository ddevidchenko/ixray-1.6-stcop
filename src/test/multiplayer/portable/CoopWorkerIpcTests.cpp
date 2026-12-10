#include "CoopWorkerIpc.h"
#include "CoopWorkerEndpoint.h"
#include "CoopWorkerInputState.h"
#include "../../../xrGame/Multiplayer/WorkerNpcCapture.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <numbers>

namespace CoopActionIpcTests { bool Run(); }

namespace CoopWorkerIpcTests
{
namespace
{
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;

constexpr TransferSubject Survivor{{0x0102030405060708, 41}, 117, 13};
constexpr MapWorker Cordon{0, 3};
constexpr MapWorker Swamps{1, 5};
constexpr MapLease Lease{Swamps, 12};
constexpr WorkerCommand Prepare{Survivor, 17, WorkerOperation::Prepare, Lease, 83, 0};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

bool CheckEncoding()
{
	const Frame Bytes = EncodeCommand(Prepare);
	bool Passed = Expect("command has a version, kind, operation and little-endian world identity", Bytes[0] == 'C' && Bytes[1] == 'M' &&
		Bytes[2] == 'W' && Bytes[3] == 2 && Bytes[4] == 1 && Bytes[5] == 1 && Bytes[8] == 8 && Bytes[15] == 1);
	Passed &= Expect("all command identities and the arrival survive encoding", DecodeCommand(Bytes) == Prepare && !DecodeReply(Bytes));
	const WorkerCommand Fence{Survivor, 17, WorkerOperation::Fence, {Cordon, 11}, 0, 0};
	const auto Reply = DecodeReply(EncodeReply({Fence, true, 0x123456789abc}));
	Passed &= Expect("frozen snapshot and echoed command survive encoding", Reply && Reply->Command == Fence && Reply->Accepted &&
		Reply->FrozenSnapshot == 0x123456789abc);
	const auto UnchangedSource = DecodeReply(EncodeReply({Fence, false, 0}));
	Passed &= Expect("a fence declined before mutation is a recoverable reply without a snapshot",
		UnchangedSource && UnchangedSource->Command == Fence && !UnchangedSource->Accepted && !UnchangedSource->FrozenSnapshot);
	const auto Rejected = DecodeReply(EncodeReply({Prepare, false, 0}));
	Passed &= Expect("a preparation rejection remains a valid reply", Rejected && !Rejected->Accepted && Rejected->Command == Prepare);
	const WorkerCommand Activate{Survivor, 0, WorkerOperation::Activate, {Cordon, 11}, 0, 143};
	Passed &= Expect("the initial activation can use transfer zero", DecodeCommand(EncodeCommand(Activate)) == Activate);
	return Passed;
}

bool CheckInvalidFrames()
{
	const Frame Good = EncodeCommand(Prepare);
	bool Passed = Expect("truncation cannot be interpreted as a complete record", !DecodeCommand(xr_span(Good).first(FrameSize - 1)));
	xr_array<u8, FrameSize + 1> Trailing{};
	std::ranges::copy(Good, Trailing.begin());
	Passed &= Expect("a frame must be exactly the negotiated size", !DecodeCommand(Trailing));
	for (const std::size_t Field : {0, 3, 4, 5, 6, 7, 64, 72})
	{
		auto Broken = Good;
		Broken[Field] = 0xff;
		Passed &= Expect("frame rejects an unknown header field or an unexpected snapshot", !DecodeCommand(Broken));
	}
	auto NoLease = Prepare;
	NoLease.Lease.Generation = 0;
	Passed &= Expect("a command cannot claim an unassigned lease", !DecodeCommand(EncodeCommand(NoLease)));
	auto Unbound = Prepare;
	Unbound.Subject.World.WorldEpoch = 0;
	Passed &= Expect("an unbound world cannot exchange commands", !DecodeCommand(EncodeCommand(Unbound)));
	Passed &= Expect("the decoder rejects a snapshot in a prepare reply", !DecodeReply(EncodeReply({Prepare, true, 91})));
	const WorkerCommand Fence{Survivor, 17, WorkerOperation::Fence, {Cordon, 11}, 0, 0};
	Passed &= Expect("an accepted fence must carry the frozen snapshot", !DecodeReply(EncodeReply({Fence, true, 0})));
	Passed &= Expect("a fenced source cannot claim it rejected the operation after returning a snapshot", !DecodeReply(EncodeReply({Fence, false, 91})));
	return Passed;
}

bool CheckPipeAndRouting()
{
	const Frame Bytes = EncodeCommand(Prepare);
	std::size_t Offset = 0;
	const auto Assembled = ReadFrame([&](xr_span<u8> Output) {
		const auto Count = std::min<std::size_t>(Output.size(), 7);
		std::ranges::copy(xr_span(Bytes).subspan(Offset, Count), Output.begin());
		Offset += Count;
		return Count;
	});
	bool Passed = Expect("fragmented pipe reads assemble exactly one frame", Assembled == Bytes && Offset == FrameSize);
	Offset = 0;
	Passed &= Expect("EOF in the middle of a frame yields no packet", !ReadFrame([&](xr_span<u8> Output) {
		if (Offset)
		{
			return std::size_t{0};
		}
		Output[0] = Bytes[Offset++];
		return Offset;
	}));
	Offset = 0;
	const auto SecondFrame = EncodeReply({Prepare, true, 0});
	xr_array<u8, FrameSize * 2> Stream{};
	std::ranges::copy(Bytes, Stream.begin());
	std::ranges::copy(SecondFrame, Stream.begin() + FrameSize);
	auto ReadBoth = [&](xr_span<u8> Output) {
		const auto Count = std::min(Output.size(), Stream.size() - Offset);
		std::ranges::copy(xr_span(Stream).subspan(Offset, Count), Output.begin());
		Offset += Count;
		return Count;
	};
	Passed &= Expect("two frames arriving together are read without crossing the boundary", ReadFrame(ReadBoth) == Bytes &&
		ReadFrame(ReadBoth) == SecondFrame && !ReadFrame(ReadBoth));
	Passed &= Expect("invalid read sizes cannot escape the receive frame", !ReadFrame([](xr_span<u8> Output) { return Output.size() + 1; }));

	MapTransfer Host(Survivor, {Cordon, 11}, 81);
	const auto Grant = Host.NextCommand();
	if (!Grant)
	{
		return false;
	}
	const auto Acknowledged = EncodeReply({*Grant, true, 0});
	Passed &= Expect("a correct echoed grant on the wrong pipe has no effect", !ReceiveReply(Host, Swamps, Acknowledged) && Host.NextCommand() == Grant);
	Passed &= Expect("a previous process incarnation on the same map cannot acknowledge the grant", !ReceiveReply(Host, {Cordon.Map, 2}, Acknowledged));
	Passed &= Expect("only the bound worker pipe can acknowledge the grant", ReceiveReply(Host, Cordon, Acknowledged) &&
		Host.CanPublish(Survivor, Grant->Lease) && !ReceiveReply(Host, Cordon, Acknowledged));
	return Passed;
}

bool CheckEndpoint()
{
	constexpr WorkerCommand Grant{Survivor, 17, WorkerOperation::Activate, Lease, 83, 91};
	constexpr WorkerCommand Fence{Survivor, 18, WorkerOperation::Fence, Lease, 0, 0};
	constexpr TransferSubject Companion{Survivor.World, Survivor.Profile + 1, 1};
	constexpr WorkerCommand CompGrant{Companion, 0, WorkerOperation::Activate, {Swamps, 1}, 0, 515};

	WorkerEndpoint Endpoint(Swamps);
	std::optional<WorkerReply> Reply;
	const auto Write = [&](const Frame& Packet) {
		Reply = DecodeReply(Packet);
		return Reply.has_value();
	};
	const auto Send = [&](WorkerEndpoint& Receiver, const WorkerCommand& Command, u32 Nodes) {
		Reply.reset();
		return Receiver.Poll(Nodes, [&](xr_span<u8> Output) {
			const Frame Packet = EncodeCommand(Command);
			std::ranges::copy(Packet, Output.begin());
			return PipeRead{PipeStatus::Data, Packet.size()};
		}, Write);
	};

	bool Passed = Expect("native preparation checks the loaded map's one-based arrival and preserves the echoed rejection",
		Send(Endpoint, Prepare, 82) == WorkerPoll::Replied && Reply && !Reply->Accepted &&
		Reply->Command == Prepare && !Reply->FrozenSnapshot);
	const auto Packet = EncodeCommand(Prepare);
	Reply.reset();
	Passed &= Expect("a partial command makes no reply",
		Endpoint.Poll(83, [&](xr_span<u8> Output) {
			std::ranges::copy(xr_span(Packet).first(7), Output.begin());
			return PipeRead{PipeStatus::Data, 7};
		}, Write) == WorkerPoll::Waiting && !Reply);
	Passed &= Expect("an empty nonblocking read retains the partial command",
		Endpoint.Poll(83, [](xr_span<u8>) { return PipeRead{PipeStatus::Idle}; }, Write) == WorkerPoll::Waiting && !Reply);
	Passed &= Expect("the next tick completes the same command against current map readiness",
		Endpoint.Poll(83, [&](xr_span<u8> Output) {
			const auto Remainder = xr_span(Packet).subspan(7);
			if (Output.size() != Remainder.size())
			{
				return PipeRead{PipeStatus::Error};
			}
			std::ranges::copy(Remainder, Output.begin());
			return PipeRead{PipeStatus::Data, Remainder.size()};
		}, Write) == WorkerPoll::Replied && Reply && Reply->Accepted && Reply->Command == Prepare);
	Passed &= Expect("both independently leased fixture survivors can activate without modifying each other's snapshots",
		Send(Endpoint, Grant, 83) == WorkerPoll::Replied && Reply && Reply->Accepted &&
		Send(Endpoint, CompGrant, 83) == WorkerPoll::Replied && Reply && Reply->Accepted);
	Passed &= Expect("fencing preserves the active checkpoint and returns the same result on retry",
		Send(Endpoint, Fence, 83) == WorkerPoll::Replied && Reply && Reply->FrozenSnapshot == Grant.Snapshot &&
		Send(Endpoint, Fence, 83) == WorkerPoll::Replied && Reply && Reply->FrozenSnapshot == Grant.Snapshot);
	Passed &= Expect("the other survivor keeps its grant after the fence",
		Send(Endpoint, CompGrant, 83) == WorkerPoll::Replied && Reply && Reply->Accepted);
	Passed &= Expect("a delayed activation cannot reopen the fenced lease",
		Send(Endpoint, Grant, 83) == WorkerPoll::Failed && !Reply);

	const MapWorker ReplacementIdentity{Swamps.Map, Swamps.Incarnation + 1};
	WorkerEndpoint WrongIncarnation(ReplacementIdentity);
	Passed &= Expect("an old incarnation cannot address a replacement process",
		Send(WrongIncarnation, Grant, 83) == WorkerPoll::Failed && !Reply);
	auto Restore = Grant;
	Restore.Lease.Worker.Incarnation++;
	Restore.Lease.Generation++;
	WorkerEndpoint InvalidArrival(ReplacementIdentity);
	Passed &= Expect("recovery cannot activate a destination node that is absent from the live grid",
		Send(InvalidArrival, Restore, 82) == WorkerPoll::Failed && !Reply);
	Passed &= Expect("a correct command cannot reopen a failed pipe",
		Send(InvalidArrival, Restore, 83) == WorkerPoll::Failed && !Reply);
	WorkerEndpoint Replacement(ReplacementIdentity);
	Passed &= Expect("a new worker can recover the committed fixture checkpoint without a local prepare",
		Send(Replacement, Restore, 83) == WorkerPoll::Replied && Reply && Reply->Accepted);
	auto ForeignWorld = Restore;
	ForeignWorld.Subject.World.WorldEpoch++;
	Passed &= Expect("an active worker cannot accept a second world",
		Send(Replacement, ForeignWorld, 83) == WorkerPoll::Failed && !Reply);

	WorkerEndpoint Stream(Swamps);
	const auto Close = [](xr_span<u8>) { return PipeRead{PipeStatus::Closed}; };
	Passed &= Expect("EOF between messages permits a clean stop",
		Stream.Poll(83, Close, Write) == WorkerPoll::Closed);
	Passed &= Expect("a clean EOF seals the worker endpoint",
		Send(Stream, Prepare, 83) == WorkerPoll::Closed && !Reply);
	WorkerEndpoint Oversize(Swamps);
	WorkerEndpoint Truncated(Swamps);
	Passed &= Expect("oversize reads and EOF inside a frame fail",
		Oversize.Poll(83, [](xr_span<u8> Out) { return PipeRead{PipeStatus::Data, Out.size() + 1}; }, Write) ==
			WorkerPoll::Failed &&
		Truncated.Poll(83, [](xr_span<u8> Out) { Out[0] = 'C'; return PipeRead{PipeStatus::Data, 1}; }, Write) ==
			WorkerPoll::Waiting &&
		Truncated.Poll(83, Close, Write) == WorkerPoll::Failed);
	WorkerEndpoint BrokenOutput(Swamps);
	Passed &= Expect("a failed reply write is a terminal transport error for the owning map worker",
		BrokenOutput.Poll(83, [&](xr_span<u8> Output) {
			std::ranges::copy(Packet, Output.begin());
			return PipeRead{PipeStatus::Data, Packet.size()};
		}, [](const Frame&) { return false; }) == WorkerPoll::Failed);
	return Passed;
}

class SnapshotBackend final : public IWorkerSurvivors
{
public:
	bool Restore(const WorkerCommand&, xr_span<const u8> Payload) noexcept override
	{
		++Restores;
		Body.assign(Payload.begin(), Payload.end());
		return true;
	}

	bool CanFence(const WorkerCommand&) noexcept override { return AllowFence; }

	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand&) noexcept override
	{
		++Captures;
		if (Body.empty())
		{
			return {};
		}
		SnapshotPayload Frozen;
		Frozen.swap(Body);
		return Frozen;
	}

	SnapshotPayload Body;
	int Restores = 0;
	int Captures = 0;
	bool AllowFence = true;
};

bool CheckSnapshotPayloads()
{
	constexpr WorkerCommand Grant{Survivor, 0, WorkerOperation::Activate, Lease, 0, 91};
	constexpr WorkerCommand Fence{Survivor, 17, WorkerOperation::Fence, Lease, 0, 0};
	const SnapshotPayload Seed(8193, 42);
	auto Frozen = Seed;
	Frozen.back() = 19;
	WorkerEndpoint Endpoint(Swamps);
	SnapshotBackend Backend;
	std::optional<WorkerExchange> Exchange;
	const auto Write = [&](const Frame& Reply, xr_span<const u8> Payload) {
		const auto Parsed = DecodeReply(Reply);
		if (!Parsed || SnapshotSize(Reply) != Payload.size())
		{
			return false;
		}
		Exchange = WorkerExchange{*Parsed, SnapshotPayload(Payload.begin(), Payload.end())};
		return true;
	};
	const auto Send = [&](WorkerEndpoint& Receiver, const WorkerCommand& Command, xr_span<const u8> Payload, bool Truncate = false) {
		Exchange.reset();
		const auto Header = EncodeCommand(Command, static_cast<u16>(Payload.size()));
		SnapshotPayload Wire(Header.begin(), Header.end());
		Wire.insert(Wire.end(), Payload.begin(), Payload.end());
		if (Truncate)
		{
			Wire.pop_back();
		}
		std::size_t Offset = 0;
		for (std::size_t Poll = 0; Poll <= Wire.size() + 1; ++Poll)
		{
			const auto Result = Receiver.Poll(83, [&](xr_span<u8> Output) {
				const auto Count = std::min({Output.size(), Wire.size() - Offset, std::size_t{13}});
				std::ranges::copy(xr_span(Wire).subspan(Offset, Count), Output.begin());
				Offset += Count;
				return PipeRead{Count ? PipeStatus::Data : PipeStatus::Closed, Count};
			}, Write, Backend);
			if (Result != WorkerPoll::Waiting)
			{
				return Result;
			}
		}
		return WorkerPoll::Failed;
	};

	const auto Header = EncodeCommand(Grant, static_cast<u16>(Seed.size()));
	bool Passed = Expect("activation headers delimit a bounded snapshot payload",
		DecodeCommand(Header) == Grant && SnapshotSize(Header) == Seed.size() &&
		!DecodeCommand(EncodeCommand(Grant, MaxSnapshotPayload + 1)));
	Passed &= Expect("snapshots are valid only on activation commands and accepted fence replies",
		!DecodeCommand(EncodeCommand(Prepare, 1)) && !DecodeCommand(EncodeCommand(Fence, 1)) &&
		!DecodeReply(EncodeReply({Grant, true, 0}, 1)));
	Passed &= Expect("the complete fragmented snapshot restores exactly once",
		Send(Endpoint, Grant, Seed) == WorkerPoll::Replied && Backend.Body == Seed && Backend.Restores == 1 &&
		Send(Endpoint, Grant, Seed) == WorkerPoll::Replied && Backend.Restores == 1);
	Backend.Body = Frozen;
	Backend.AllowFence = false;
	MapTransfer DeclinedSource(Survivor, Lease, Grant.Snapshot);
	Passed &= Expect("a dead or otherwise ineligible source can decline the fence before taking its inventory",
		DeclinedSource.AcceptReply({Grant, true, 0}) && DeclinedSource.Begin(Fence.Transfer, Cordon, 1) &&
		DeclinedSource.AcceptReply({*DeclinedSource.NextCommand(), true, 0}) &&
		Send(Endpoint, Fence, {}) == WorkerPoll::Replied && Exchange && !Exchange->Reply.Accepted &&
		Exchange->Payload.empty() && Backend.Captures == 0 && Backend.Body == Frozen &&
		DeclinedSource.AcceptReply(Exchange->Reply) && DeclinedSource.Phase() == TransferPhase::Active && DeclinedSource.CanPublish(Survivor, Lease));
	Backend.AllowFence = true;
	Passed &= Expect("fence removes the live actor and retry returns the same newly captured bytes",
		Send(Endpoint, Fence, {}) == WorkerPoll::Replied && Backend.Body.empty() && Backend.Captures == 1 &&
		Exchange && Exchange->Reply.FrozenSnapshot != Grant.Snapshot && Exchange->Payload == Frozen &&
		Send(Endpoint, Fence, {}) == WorkerPoll::Replied && Backend.Captures == 1 && Exchange && Exchange->Payload == Frozen);
	auto Replacement = Grant;
	Replacement.Lease.Generation++;
	Replacement.Snapshot++;
	Passed &= Expect("a new lease restores the frozen state, including the final byte",
		Send(Endpoint, Replacement, Frozen) == WorkerPoll::Replied && Backend.Body == Frozen && Backend.Restores == 2);
	Passed &= Expect("different bytes cannot be replayed as the same activation",
		Send(Endpoint, Replacement, Seed) == WorkerPoll::Failed && Backend.Restores == 2);
	WorkerEndpoint Truncated(Swamps);
	Passed &= Expect("EOF in a payload cannot activate a survivor",
		Send(Truncated, Grant, Seed, true) == WorkerPoll::Failed && Backend.Restores == 2);
	WorkerEndpoint Missing(Swamps);
	Passed &= Expect("a real survivor cannot activate from a reference alone",
		Send(Missing, Grant, {}) == WorkerPoll::Failed && Backend.Restores == 2);
	SnapshotBackend Empty;
	WorkerEndpoint WrongLease(Swamps);
	const auto WrongFence = [&](WorkerCommand Command) {
		const auto Packet = EncodeCommand(Command);
		return WrongLease.Poll(83, [&](xr_span<u8> Output) {
			std::ranges::copy(Packet, Output.begin());
			return PipeRead{PipeStatus::Data, Packet.size()};
		}, Write, Empty);
	};
	Passed &= Expect("a fence without a matching active lease never reaches live capture",
		WrongFence(Fence) == WorkerPoll::Failed && Empty.Captures == 0);

	MapTransfer Host(Survivor, Lease, Grant.Snapshot);
	const auto Active = Host.NextCommand();
	bool Ready = Active && Host.AcceptReply({*Active, true, 0}) && Host.Begin(Fence.Transfer, Cordon, 1);
	const auto PrepareDestination = Host.NextCommand();
	Ready = Ready && PrepareDestination && Host.AcceptReply({*PrepareDestination, true, 0});
	Passed &= Expect("the coordinator cannot accept a fence header on its own while snapshot bytes are in flight",
		Ready && !ReceiveReply(Host, Swamps, EncodeReply({Fence, true, 92}, 1)) && Host.NextCommand() == Fence);
	return Passed;
}
bool CheckReplyBackpressure()
{
	WorkerReplyBuffer Buffer;
	const Frame Header = EncodeReply({Prepare, true, 0});
	SnapshotPayload Body(MaxSnapshotPayload + 1);
	for (std::size_t Index = 0; Index < Body.size(); ++Index)
	{
		Body[Index] = static_cast<u8>(Index % 251);
	}
	bool Passed = Expect("oversize replies never occupy the queue", !Buffer.Queue(Header, Body) && !Buffer.HasReply());
	Body.pop_back();
	Passed &= Expect("there is room for one maximal reply only", Buffer.Queue(Header, Body) && !Buffer.Queue(Header, {}));
	Passed &= Expect("a full pipe leaves the original bytes queued",
		Buffer.Flush([](xr_span<const u8>) { return PipeRead{PipeStatus::Idle}; }) == WorkerPoll::Waiting && Buffer.HasReply());
	SnapshotPayload Written;
	const auto Write = [&](xr_span<const u8> Remaining) {
		const auto Chunk = Remaining.first(std::min<std::size_t>(997, Remaining.size()));
		Written.insert(Written.end(), Chunk.begin(), Chunk.end());
		return PipeRead{PipeStatus::Data, Chunk.size()};
	};
	for (std::size_t Call = 0; Buffer.HasReply() && Call < 60; ++Call)
	{
		const auto Progress = Buffer.Flush(Write);
		if (Progress == WorkerPoll::Failed)
		{
			break;
		}
	}
	Passed &= Expect("short writes preserve the header and payload byte order",
		!Buffer.HasReply() && Written.size() == FrameSize + Body.size() && std::ranges::equal(xr_span(Written).first(FrameSize), Header) &&
		std::ranges::equal(xr_span(Written).subspan(FrameSize), Body));
	Passed &= Expect("an impossible count cannot complete a queued reply", Buffer.Queue(Header, {}) &&
		Buffer.Flush([](xr_span<const u8> Bytes) { return PipeRead{PipeStatus::Data, Bytes.size() + 1}; }) == WorkerPoll::Failed);
	return Passed;
}

bool CheckGameplayWire()
{
	using namespace Multiplayer;
	const GameplayAddress Address{Survivor, Lease, {3, 5, Survivor.Life}, 2, 12, GameplayOperation::SubmitInput};
	const GameplayRequest Input{Address, {0, 29, 127, -127, 0x9999, -16384, PlayerHeldButtonMask}};
	const auto Packet = EncodeGameplayRequest(Input);
	bool Passed = Expect("gameplay commands preserve the full input, lease and connection identity",
		DecodeGameplayRequest(Packet) == Input && !DecodeCommand(Packet) &&
		!DecodeGameplayRequest(xr_span(Packet).first(FrameSize - 1)));
	auto Invalid = Input;
	Invalid.Input.Forward = -128;
	Passed &= Expect("the private pipe enforces the same axis bounds as LAN input", !DecodeGameplayRequest(EncodeGameplayRequest(Invalid)));
	Invalid = Input;
	Invalid.Input.HeldButtons |= 0x8000;
	Passed &= Expect("unassigned held buttons are rejected", !DecodeGameplayRequest(EncodeGameplayRequest(Invalid)));
	auto BadPacket = Packet;
	BadPacket[7] = 128;
	Passed &= Expect("reserved bits fail closed", !DecodeGameplayRequest(BadPacket));

	auto Read = Address;
	Read.Operation = GameplayOperation::ReadActor;
	Read.ConnectionEpoch = 0;
	const GameplayRequest ReadInventory{{Address.Subject, Address.Lease, Address.Body,
		Address.ConnectionEpoch, Address.RequestId, GameplayOperation::ReadInventory}};
	Passed &= Expect("an owner inventory read has its own bound gameplay operation",
		DecodeGameplayRequest(EncodeGameplayRequest(ReadInventory)) == ReadInventory);

	OwnerInventoryItems Items;
	const auto Section = *EquipmentSection::Parse("wpn_pm");
	for (u16 Index = 0; Index < MaxOwnerInventoryItems; ++Index)
	{
		Items.push_back({static_cast<u16>(Index + 100), 0x100000008ull + Index, Section, .75f,
			InventoryPlace::Ruck, 0, Index == 0});
	}
	const GameplayReply Inventory{ReadInventory.Address, true, {}, Items};
	SnapshotPayload InventoryBytes(Items.size() * OwnerInventoryItemBytes);
	const auto InventoryHeader = EncodeGameplayReply(Inventory);
	Passed &= Expect("the private pipe preserves a full pack and upgraded items with worker births",
		EncodeOwnerInventoryItems(Items, ReadInventory.Address.Body, InventoryBytes) &&
		GameplayReplySize(InventoryHeader, ReadInventory.Address) == InventoryBytes.size() &&
		DecodeGameplayReply(InventoryHeader, ReadInventory.Address, InventoryBytes) == Inventory);
	Passed &= Expect("an inventory reply must match the request's connection and exact length",
		!DecodeGameplayReply(InventoryHeader, ReadInventory.Address, xr_span(InventoryBytes).first(InventoryBytes.size() - 1)) &&
		!GameplayReplySize(InventoryHeader, GameplayAddress{Address.Subject, Address.Lease, Address.Body,
			Address.ConnectionEpoch + 1, Address.RequestId, GameplayOperation::ReadInventory}));
	Items[1].ObjectId = Items[0].ObjectId;
	Passed &= Expect("an inventory revision cannot contain two births for the same object",
		!EncodeOwnerInventoryItems(Items, ReadInventory.Address.Body, InventoryBytes));
	const GameplayReply EmptyInventory{ReadInventory.Address, true, {}, OwnerInventoryItems{}};
	Passed &= Expect("an accepted empty pack is distinct from an unavailable inventory",
		DecodeGameplayReply(EncodeGameplayReply(EmptyInventory), ReadInventory.Address, {}) == EmptyInventory &&
		!GameplayReplySize(EncodeGameplayReply({ReadInventory.Address, true}), ReadInventory.Address));
	const ActorSnapshot State{25, {1, 2, 3}, {4, 5, 6}, .5f, -.25f, 0, true, .75f,
		SurvivorConditions{.875f, .125f, .5f, .25f},
		SurvivorEquipment{2, EquippedFirearmState{15, 71, *EquipmentSection::Parse("wpn_pm"), 6, 1, 120'432}}, 4052507450u};
	const GameplayReply Reply{Read, true, State};
	const auto Header = EncodeGameplayReply(Reply);
	const auto Bytes = EncodeActorSnapshot(State);
	Passed &= Expect("the worker actor record carries the public profile and private equipment in a fixed body",
		GameplayReplySize(Header, Read) == 144 && Bytes.size() == 144);
	Passed &= Expect("an actor snapshot uses a fixed body and preserves serial zero as an applied command",
		GameplayReplySize(Header, Read) == ActorSnapshotSize && DecodeGameplayReply(Header, Read, Bytes) == Reply);
	auto WithoutConditions = Reply;
	WithoutConditions.Snapshot->Conditions.reset();
	auto ZeroConditions = Reply;
	ZeroConditions.Snapshot->Conditions = SurvivorConditions{};
	Passed &= Expect("zero conditions and missing conditions have distinct wire meanings",
		DecodeGameplayReply(EncodeGameplayReply(ZeroConditions), Read, EncodeActorSnapshot(*ZeroConditions.Snapshot)) == ZeroConditions &&
		DecodeGameplayReply(EncodeGameplayReply(WithoutConditions), Read, EncodeActorSnapshot(*WithoutConditions.Snapshot)) ==
			WithoutConditions);
	Passed &= Expect("condition bytes are rejected when their presence flag is clear",
		!DecodeGameplayReply(EncodeGameplayReply(WithoutConditions), Read, Bytes));
	auto InvalidConditions = State;
	InvalidConditions.Conditions->Radiation = std::numeric_limits<f32>::infinity();
	Passed &= Expect("invalid condition values cannot reach the coordinator",
		!DecodeGameplayReply(Header, Read, EncodeActorSnapshot(InvalidConditions)));
	auto WithoutEquipment = Reply;
	WithoutEquipment.Snapshot->Equipment.reset();
	auto Holstered = Reply;
	Holstered.Snapshot->Equipment = SurvivorEquipment{};
	Passed &= Expect("a holstered survivor and a reply without equipment data have distinct wire meanings",
		DecodeGameplayReply(EncodeGameplayReply(Holstered), Read, EncodeActorSnapshot(*Holstered.Snapshot)) == Holstered &&
		DecodeGameplayReply(EncodeGameplayReply(WithoutEquipment), Read, EncodeActorSnapshot(*WithoutEquipment.Snapshot)) == WithoutEquipment);
	Passed &= Expect("gear bytes require a presence flag, and the public profile survives without private equipment",
		!DecodeGameplayReply(EncodeGameplayReply(WithoutEquipment), Read, Bytes) &&
		DecodeGameplayReply(EncodeGameplayReply(WithoutEquipment), Read, EncodeActorSnapshot(*WithoutEquipment.Snapshot)) ==
			WithoutEquipment);
	auto HiddenReserve = EncodeActorSnapshot(*Holstered.Snapshot);
	HiddenReserve[HiddenReserve.size() - EquipmentSection::Capacity - 2 * sizeof(u32)] = 1;
	Passed &= Expect("a holstered survivor cannot carry an orphan reserve count",
		!DecodeGameplayReply(EncodeGameplayReply(Holstered), Read, HiddenReserve));
	auto NonFirearm = Reply;
	NonFirearm.Snapshot->Equipment = SurvivorEquipment{6};
	Passed &= Expect("an active non-firearm slot can be reported without inventing a weapon",
		DecodeGameplayReply(EncodeGameplayReply(NonFirearm), Read, EncodeActorSnapshot(*NonFirearm.Snapshot)) == NonFirearm);
	auto WithoutHealth = Reply;
	WithoutHealth.Snapshot->Health.reset();
	auto Dead = Reply;
	Dead.Snapshot->Alive = false;
	Dead.Snapshot->Health = 0.f;
	Passed &= Expect("zero health is distinct from an absent sample",
		DecodeGameplayReply(EncodeGameplayReply(Dead), Read, EncodeActorSnapshot(*Dead.Snapshot)) == Dead &&
		DecodeGameplayReply(EncodeGameplayReply(WithoutHealth), Read, EncodeActorSnapshot(*WithoutHealth.Snapshot)) == WithoutHealth);
	Passed &= Expect("health bytes require the presence flag",
		!DecodeGameplayReply(EncodeGameplayReply(WithoutHealth), Read, Bytes));
	auto OldHeader = Header;
	OldHeader[3] = 3;
	Passed &= Expect("an old pipe protocol cannot use the new fixed record length", !GameplayReplySize(OldHeader, Read));
	auto WrongRead = Read;
	++WrongRead.RequestId;
	Passed &= Expect("an unrelated reply or a truncated snapshot cannot complete an exchange",
		!GameplayReplySize(Header, WrongRead) && !DecodeGameplayReply(Header, Read, xr_span(Bytes).first(Bytes.size() - 1)));
	auto InvalidState = State;
	InvalidState.Position[0] = std::numeric_limits<f32>::infinity();
	Passed &= Expect("non-finite snapshots are rejected", !DecodeGameplayReply(Header, Read, EncodeActorSnapshot(InvalidState)));
	for (const f32 Health : {-0.01f, 1.01f, std::numeric_limits<f32>::quiet_NaN()})
	{
		auto InvalidHealth = State;
		InvalidHealth.Health = Health;
		Passed &= Expect("out-of-range or non-finite worker health is rejected",
			!DecodeGameplayReply(Header, Read, EncodeActorSnapshot(InvalidHealth)));
	}
	Passed &= Expect("an accepted sample must provide a snapshot", !GameplayReplySize(EncodeGameplayReply({Read, true}), Read));
	const GameplayReply Rejected{Read};
	const auto Rejection = EncodeGameplayReply(Rejected);
	Passed &= Expect("stale live requests get a well-formed negative response without a body",
		GameplayReplySize(Rejection, Read) == 0 && DecodeGameplayReply(Rejection, Read, {}) == Rejected);
	return Passed;
}

bool CheckWorkerInput()
{
	using namespace Multiplayer;
	WorkerInputState First;
	WorkerInputState Second;
	const UserCommand BeforeWrap{u32(-1), 22, 127, 0, 321, 0, 0};
	const UserCommand AfterWrap{0, 5, 0, -127, 642, 0, 0};
	bool Passed = Expect("input requires a bound connection",
		!First.Bind(0) && !First.Stage(1, BeforeWrap, 100) && !First.Consume(100));
	Passed &= Expect("each body has its own command lane",
		First.Bind(3) && Second.Bind(3) && First.Stage(3, BeforeWrap, 100) &&
		Second.Stage(3, AfterWrap, 100) && !First.LastApplied() &&
		First.Consume(101) == BeforeWrap && Second.Consume(101) == AfterWrap);
	Passed &= Expect("the newest serial wins across wrap and stale epochs cannot submit",
		First.Stage(3, AfterWrap, 102) && !First.Stage(3, BeforeWrap, 103) &&
		!First.Stage(3, AfterWrap, 104) && !First.Stage(4, BeforeWrap, 104) &&
		!First.Stage(2, BeforeWrap, 104) && First.Consume(105) == AfterWrap && First.LastApplied() == 0);
	Passed &= Expect("input replay and idempotent bind cannot renew a held command",
		First.Bind(3) && First.Consume(102 + WorkerInputState::HoldMs) == AfterWrap &&
		!First.Consume(103 + WorkerInputState::HoldMs) && First.LastApplied() == 0);
	Passed &= Expect("a new epoch clears hold and serial without permitting an old rebind",
		First.Bind(4) && !First.Bind(3) && !First.Consume(118) && !First.LastApplied() &&
		First.Stage(4, BeforeWrap, u32(-1)) && First.Consume(0) == BeforeWrap &&
		!First.Consume(WorkerInputState::HoldMs));
	Passed &= Expect("a command that expired before its first physics step stays unapplied",
		Second.Bind(4) && Second.Stage(4, BeforeWrap, 200) && !Second.Consume(201 + WorkerInputState::HoldMs) &&
		!Second.LastApplied() && !Second.Stage(4, BeforeWrap, 201 + WorkerInputState::HoldMs));
	return Passed;
}
class GameplayBackend final : public IWorkerSurvivors
{
public:
	bool Restore(const WorkerCommand&, xr_span<const u8>) noexcept override { return true; }
	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand&) noexcept override { return SnapshotPayload{1}; }
	std::optional<Multiplayer::EntityRef> BodyFor(const WorkerCommand& Command) noexcept override
	{
		return Multiplayer::EntityRef{static_cast<u16>(Command.Subject.Profile), static_cast<u32>(Command.Lease.Generation), Command.Subject.Life};
	}
	bool ApplyGameplay(const GameplayRequest& Request, GameplayReply& Reply) noexcept override
	{
		const auto& Address = Request.Address;
		auto& Lane = Address.Subject == Survivor ? First : Second;
		switch (Address.Operation)
		{
		case GameplayOperation::BindInput: return Lane.Bind(Address.ConnectionEpoch);
		case GameplayOperation::SubmitInput: return Lane.Stage(Address.ConnectionEpoch, Request.Input, Tick);
		case GameplayOperation::ReadInventory:
			Reply.Inventory = Inventory;
			return true;
		case GameplayOperation::ReadActor:
			Reply.Snapshot = ActorSnapshot{.Tick = Tick, .Position = {static_cast<f32>(Address.Body.ObjectId), 0, 0},
				.LastAppliedInput = Lane.LastApplied(), .Alive = true};
			return true;
		}
		return false;
	}

	WorkerInputState First;
	WorkerInputState Second;
	OwnerInventoryItems Inventory;
	u32 Tick = 41;
};

bool CheckGameplayRouting()
{
	const TransferSubject Companion{Survivor.World, Survivor.Profile + 1, 1};
	const WorkerCommand Grant{Survivor, 0, WorkerOperation::Activate, Lease, 0, 1};
	const WorkerCommand OtherGrant{Companion, 0, WorkerOperation::Activate, {Swamps, 5}, 0, 1};
	GameplayBackend Backend;
	WorkerEndpoint Endpoint(Swamps);
	const SnapshotPayload Seed{1};
	Frame Receipt{};
	SnapshotPayload Payload;
	const auto Exchange = [&](const Frame& Packet, xr_span<const u8> Body = {}) {
		std::size_t Offset = 0;
		const auto Read = [&](xr_span<u8> Output) {
			const auto Segment = Offset < FrameSize ? xr_span<const u8>(Packet).subspan(Offset) : Body.subspan(Offset - FrameSize);
			const auto Count = std::min({Output.size(), Segment.size(), std::size_t{19}});
			std::ranges::copy(Segment.first(Count), Output.begin());
			Offset += Count;
			return Count ? PipeRead{PipeStatus::Data, Count} : PipeRead{PipeStatus::Idle};
		};
		const auto Write = [&](const Frame& Reply, xr_span<const u8> Bytes) {
			Receipt = Reply;
			Payload.assign(Bytes.begin(), Bytes.end());
			return true;
		};
		for (std::size_t Poll = 0; Poll <= Packet.size() + Body.size(); ++Poll)
		{
			const auto Result = Endpoint.Poll(83, Read, Write, Backend);
			if (Result != WorkerPoll::Waiting)
			{
				return Result;
			}
		}
		return WorkerPoll::Waiting;
	};
	const auto Activate = [&](const WorkerCommand& Command) {
		return Exchange(EncodeCommand(Command, 1), Seed) == WorkerPoll::Replied &&
			DecodeReply(Receipt).and_then([](auto Reply) { return Reply.Body; }) == Backend.BodyFor(Command);
	};
	bool Passed = Expect("activation and its retry return the live body generation",
		Activate(Grant) && Activate(OtherGrant) && Activate(Grant));
	const auto Send = [&](GameplayAddress Address, Multiplayer::UserCommand Input = {}) {
		if (Exchange(EncodeGameplayRequest({Address, Input})) != WorkerPoll::Replied)
		{
			return std::optional<GameplayReply>{};
		}
		return DecodeGameplayReply(Receipt, Address, Payload);
	};
	const GameplayAddress First{Survivor, Grant.Lease, *Backend.BodyFor(Grant), 2, 1, GameplayOperation::BindInput};
	const GameplayAddress Second{Companion, OtherGrant.Lease, *Backend.BodyFor(OtherGrant), 3, 2, GameplayOperation::BindInput};
	Passed &= Expect("both bodies can bind independently", Send(First) == GameplayReply{First, true} &&
		Send(Second) == GameplayReply{Second, true});
	auto Bad = First;
	Bad.Body.ObjectId = Second.Body.ObjectId;
	Passed &= Expect("a correct life and lease cannot control another object", Send(Bad) == GameplayReply{Bad});
	Bad = First;
	++Bad.Body.Generation;
	Passed &= Expect("a correct object number with the wrong generation cannot bind", Send(Bad) == GameplayReply{Bad});
	Bad = First;
	++Bad.Lease.Generation;
	Passed &= Expect("an old lease cannot borrow the body's input lane", Send(Bad) == GameplayReply{Bad});
	Bad = First;
	++Bad.Lease.Worker.Incarnation;
	Passed &= Expect("a stale worker incarnation cannot borrow the body's input lane", Send(Bad) == GameplayReply{Bad});
	auto Input = First;
	Input.Operation = GameplayOperation::SubmitInput;
	const Multiplayer::UserCommand Command{6, 8, 127, 0, 0, 0, 0};
	Passed &= Expect("one worker accepts input only for the selected body",
		Send(Input, Command) == GameplayReply{Input, true} && Send(Input, Command) == GameplayReply{Input} &&
		Backend.First.Consume(++Backend.Tick) == Command && !Backend.Second.Consume(Backend.Tick));
	auto Read = First;
	Read.Operation = GameplayOperation::ReadActor;
	Read.ConnectionEpoch = 0;
	const auto Snapshot = Send(Read);
	Passed &= Expect("snapshot echoes the exact live body and reports the tick that consumed its command",
		Snapshot && Snapshot->Snapshot && Snapshot->Snapshot->Tick == 42 && Snapshot->Snapshot->LastAppliedInput == 6);
	auto ReadInventory = First;
	ReadInventory.Operation = GameplayOperation::ReadInventory;
	auto StaleInventory = ReadInventory;
	--StaleInventory.ConnectionEpoch;
	Passed &= Expect("the worker rejects an outdated connection epoch for the same inventory",
		Send(StaleInventory) == GameplayReply{StaleInventory} &&
		Send(ReadInventory) == GameplayReply{ReadInventory, true, {}, OwnerInventoryItems{}});

	const OwnerInventoryItem Item{77, 12, *EquipmentSection::Parse("wpn_pm"), .5f, Multiplayer::InventoryPlace::Slot, 2, true};
	Backend.Inventory = {Item, Item};
	Passed &= Expect("an invalid live inventory rejects just that read",
		Send(ReadInventory) == GameplayReply{ReadInventory});
	Backend.Inventory = {Item};
	Passed &= Expect("a valid inventory can still be read after the rejected capture",
		Send(ReadInventory) == GameplayReply{ReadInventory, true, {}, Backend.Inventory});

	const WorkerCommand Fence{Survivor, 89, WorkerOperation::Fence, Lease, 0, 0};
	Passed &= Expect("a fenced body cannot be sampled or accept more input",
		Exchange(EncodeCommand(Fence)) == WorkerPoll::Replied && Send(Read) == GameplayReply{Read} &&
		Send(ReadInventory) == GameplayReply{ReadInventory} && Send(Input, Command) == GameplayReply{Input} &&
		Send(Second) == GameplayReply{Second, true});
	return Passed;
}

bool CheckPortalContacts()
{
	const auto Exit = PortalName::Parse("to_swamps_1");
	if (!Exit)
	{
		return false;
	}
	const PortalContact Inside{true, Exit};
	PortalEntryTracker First, Second;
	First.Observe(true, Inside);
	Second.Observe(true, {});
	Second.Observe(true, Inside);
	bool Passed = Expect("only a survivor already observed outside can enter a portal",
		!First.Take() && Second.Take() == Exit && !Second.Take());
	Second.Observe(true, Inside);
	Passed &= Expect("remaining inside cannot request another trip", !Second.Take());
	First.Observe(true, {});
	First.Observe(true, {true});
	First.Observe(true, Inside);
	Passed &= Expect("ambiguous or blocked overlap cannot rearm a portal", !First.Take());
	First.Observe(true, {});
	First.Observe(true, Inside);
	First.Observe(false, {});
	First.Observe(true, Inside);
	Passed &= Expect("death clears a queued entry and spawn inside stays blocked", !First.Take());
	First.Observe(true, {});
	First.Observe(true, Inside);
	First.Observe(true, {});
	Passed &= Expect("leaving before a capture discards the obsolete entry", !First.Take());
	First.Observe(true, Inside);
	return Passed && Expect("a fresh entry after leaving reports once", First.Take() == Exit);
}

bool CheckPortalWire()
{
	const MapGameplayKey Key{Survivor.World, Swamps, 42};
	const MapGameplayRequest Request{Key, 0};
	MapGameplayCapture Capture{7, 0, 2};
	Capture.Roster[0] = {{117, 12, {1, 21, 13}}, {.Tick = 7, .Alive = true, .Health = .25f,
		.Conditions = SurvivorConditions{.125f, .25f, .5f, .75f},
		.Equipment = SurvivorEquipment{2, EquippedFirearmState{27, 15, *EquipmentSection::Parse("wpn_pm"), 7, 0, 100'400}}}, PortalName::Parse("exit_A")};
	Capture.Roster[1] = {{118, 13, {2, 22, 1}}, {.Tick = 7, .Alive = true, .Health = .75f}};
	const auto Frame = EncodeMapGameplayReply({Key, Capture});
	const auto Decoded = Frame ? DecodeMapGameplayReply(Frame->Header, Request, Frame->Payload()) : std::nullopt;
	if (!Expect("a portal report belongs to one exact actor on the map capture",
		Capture.Roster[0].Portal && Decoded && Decoded->Capture && std::ranges::equal(Decoded->Capture->Actors(), Capture.Actors())))
	{
		return false;
	}
	auto Broken = *Frame;
	Broken.Bytes[2 * MapActorSampleSize] = 2;
	bool Passed = Expect("portal sidecars reject a foreign roster index and a truncated name",
		!DecodeMapGameplayReply(Broken.Header, Request, Broken.Payload()) &&
		!DecodeMapGameplayReply(Frame->Header, Request, Frame->Payload().first(Frame->Size - 1)));
	Broken = *Frame;
	Broken.Bytes[2 * MapActorSampleSize + 1] = '/';
	Passed &= Expect("portal sidecars reject noncanonical names", !DecodeMapGameplayReply(Broken.Header, Request, Broken.Payload()));
	Capture.Roster[1].Portal = Capture.Roster[0].Portal;
	const auto Two = EncodeMapGameplayReply({Key, Capture});
	if (!Two)
	{
		return false;
	}
	Broken = *Two;
	Broken.Bytes[2 * MapActorSampleSize + MapPortalSampleSize] = 0;
	Passed &= Expect("one roster slot cannot report two portal entries in one capture",
		!DecodeMapGameplayReply(Broken.Header, Request, Broken.Payload()));
	Capture.Roster[0].State.Alive = false;
	return Passed && Expect("a dead body cannot carry a portal report", !EncodeMapGameplayReply({Key, Capture}));
}

Multiplayer::Wire::StalkerCombatantSnapshot SampleStalker(u16 Index)
{
	using namespace Multiplayer::Wire;
	return {{.Participant = {1000u + Index}, .Body = {static_cast<u16>(600 + Index), 3, 5},
		.BodyProfileId = 7, .Position = {static_cast<f32>(Index), 2.f, 3.f}}, 9,
		{3, 21, 12}, {}, SnapshotRootMotion::Simulation, SnapshotTraversal::None, 0};
}

Multiplayer::Wire::MutantCombatantSnapshot SampleMutant(u16 Index)
{
	using namespace Multiplayer::Wire;
	const auto Object = static_cast<u16>(900 + Index);
	return {{.Participant = CoopNpcParticipant(Object), .Body = {Object, 4, 4},
		.BodyProfileId = 19, .Position = {static_cast<f32>(Index), 3.f, -5.f}}, 32,
		{3, 21, 12}, {}, SnapshotRootMotion::Simulation, 200, -500};
}

WorkerStalkerObservation ObserveStalker(Multiplayer::WorkerObjectLifetime Life = {40, 4})
{
	return {.Life = Life, .Profile = {7, 9}, .Position = {1, 2, 3}, .Velocity = {4, 5, 6},
		.BodyYaw = -std::numbers::pi_v<f32> / 2, .AimYaw = std::numbers::pi_v<f32>, .AimPitch = 2,
		.Stance = Multiplayer::Wire::SnapshotStance::Crouched, .Alive = true, .AnimationDriven = true};
}

bool CheckNpcProfileKeys()
{
	bool Passed = Expect("native profile IDs match the client's canonical nonzero decimal keys",
		ParseCoopNpcProfileId("7") == 7 && ParseCoopNpcProfileId("4294967295") == u32(-1) &&
		!ParseCoopNpcProfileId("07") && !ParseCoopNpcProfileId("0") && !ParseCoopNpcProfileId("4294967296") &&
		!ParseCoopNpcProfileId("7x") && !ParseCoopNpcProfileId(""));
	Passed &= Expect("a mesh can match by case, path separator and optional OGF extension only",
		CoopNpcModelMatches("Actors/Example/Skin", "actors\\example\\skin.OGF") &&
		!CoopNpcModelMatches("actors/anotherskin", "actors/skin") && !CoopNpcModelMatches("", ".ogf"));
	return Passed;
}

bool CheckCommittedStalkerCapture()
{
	using namespace Multiplayer;
	WorkerStalkerCapture Capture;
	auto Native = ObserveStalker();
	int LegsBlend = 1, ActionBlend = 2;
	Native.Locomotion = {3, .5f, &LegsBlend, 1};
	Native.Action = {4, .25f, &ActionBlend, 7};
	constexpr u64 BeforeWrap = std::numeric_limits<u32>::max();
	const bool Published = Capture.Commit(BeforeWrap, xr_span(&Native, 1));
	const auto First = Capture.Read(static_cast<u32>(BeforeWrap));
	if (!Expect("only the exact committed worker tick exposes a stalker capture",
		Published && First.size() == 1 && Capture.Read(0).empty()))
	{
		return false;
	}
	const auto Original = First.front();
	bool Passed = Expect("native body birth, view, solved motion and authored tracks survive the sample",
		Original.State.Participant == CoopNpcParticipant(Native.Life.Id) && Original.State.Body == EntityRef{40, 4, 4} &&
		Original.State.BodyProfileId == 7 && Original.AnimationProfileId == 9 &&
		Original.State.Position == Native.Position && Original.State.Velocity == Native.Velocity &&
		Original.State.BodyYaw == 49152 && Original.State.AimYaw == 32768 && Original.State.AimPitch == 16384 &&
		Original.State.Stance == Wire::SnapshotStance::Crouched && Original.RootMotion == Wire::SnapshotRootMotion::AnimationDriven &&
		Original.Locomotion == Wire::SnapshotAnimationChannel{3, 32768, u32(-1)} &&
		Original.Action == Wire::SnapshotAnimationChannel{4, 16384, u32(-1)});

	Native.Position[0] = 9;
	Native.Profile = {12, 14};
	Native.Action.PlaybackGeneration++;
	Passed &= Expect("a new play on the same blend restarts the action tick across wire wrap",
		Capture.Commit(BeforeWrap + 1, xr_span(&Native, 1)) && Capture.Read(u32(-1)).empty());
	const auto Wrapped = Capture.Read(0);
	if (!Expect("continuing locomotion retains its start tick and the same birth keeps its published profiles",
		Wrapped.size() == 1 && Wrapped.front().State.Position[0] == 9 && Wrapped.front().Locomotion == Original.Locomotion &&
		Wrapped.front().Action == Wire::SnapshotAnimationChannel{4, 16384, 0} &&
		Wrapped.front().State.BodyProfileId == 7 && Wrapped.front().AnimationProfileId == 9))
	{
		return false;
	}

	Native.Alive = false;
	Passed &= Expect("death at commit keeps the body and clears its active motion channels",
		Capture.Commit(BeforeWrap + 2, xr_span(&Native, 1)));
	const auto Death = Capture.Read(1);
	Passed &= Expect("the corpse retains the same body until it leaves the authoritative roster",
		Death.size() == 1 && Death.front().State.Body == Original.State.Body && Death.front().IsDead() &&
		Death.front().Locomotion.SemanticId == 0 && Death.front().Action.SemanticId == 0 &&
		Death.front().RootMotion == Wire::SnapshotRootMotion::Simulation);
	Native.Alive = true;
	Passed &= Expect("a dead birth stays dead and an empty committed roster removes it",
		Capture.Commit(BeforeWrap + 3, xr_span(&Native, 1)) && Capture.Read(2).size() == 1 &&
		Capture.Read(2).front().IsDead() && Capture.Commit(BeforeWrap + 4, {}) && !Capture.Find(Native.Life));
	auto Replacement = ObserveStalker({40, 5});
	Replacement.Locomotion = {3, .2f, &LegsBlend, 1};
	Replacement.Profile = {8, 10};
	Passed &= Expect("slot reuse starts a new live birth and motion timeline",
		Capture.Commit(BeforeWrap + 5, xr_span(&Replacement, 1)));
	const auto NewBody = Capture.Read(4);
	return Expect("replacement is independent of the retired corpse and prior skin",
		NewBody.size() == 1 && !NewBody.front().IsDead() && NewBody.front().State.Body == EntityRef{40, 5, 5} &&
		NewBody.front().State.BodyProfileId == 8 && NewBody.front().Locomotion.StartTick == 4) && Passed;
}

bool CheckCommittedMutantCapture()
{
	using namespace Multiplayer;
	WorkerNpcCapture Capture;
	const auto Stalker = ObserveStalker();
	WorkerMutantObservation Mutant{.Life = {61, 8}, .Profile = {12, 14}, .Position = {3.f, 4.f, 7.f},
		.BodyYaw = -std::numbers::pi_v<f32> / 2.f, .BodyPitch = std::numbers::pi_v<f32> / 4.f,
		.BodyRoll = -std::numbers::pi_v<f32>, .AimYaw = std::numbers::pi_v<f32>,
		.AimPitch = -std::numbers::pi_v<f32> / 4.f};
	int Walk = 0;
	int Script = 0;
	Mutant.Locomotion = {3, .5f, &Walk, 1};
	const auto Commit = [&](u64 Tick) { return Capture.Commit(Tick, xr_span(&Stalker, 1), xr_span(&Mutant, 1)); };
	constexpr u64 BeforeWrap = std::numeric_limits<u32>::max();
	if (!Expect("one committed tick exposes both native NPC kinds", Commit(BeforeWrap) &&
		Capture.ReadStalkers(u32(-1)).size() == 1 && Capture.ReadMutants(u32(-1)).size() == 1 &&
		Capture.ReadMutants(0).empty()))
	{
		return false;
	}

	const auto First = Capture.ReadMutants(u32(-1)).front();
	bool Passed = Expect("a new mutant has its exact birth, body and aim orientation, and authored motion",
		First.State.Participant == CoopNpcParticipant(61) && First.State.Body == EntityRef{61, 8, 8} &&
		First.State.BodyProfileId == 12 && First.AnimationProfileId == 14 && First.State.Position == Mutant.Position &&
		First.State.Velocity == xr_array<f32, 3>{} && First.State.BodyYaw == 49152 && First.BodyPitch == 8192 &&
		First.BodyRoll == -32768 && First.State.AimYaw == 32768 && First.State.AimPitch == -8192 &&
		First.Locomotion == Wire::SnapshotAnimationChannel{3, 32768, u32(-1)});

	Mutant.Position[1] += 1.f;
	Mutant.Airborne = true;
	Mutant.Visibility = WorkerMutantVisibility::Hidden;
	Passed &= Expect("a concealed flying mutant remains in the same committed roster", Commit(BeforeWrap + 1));
	const auto Flight = Capture.ReadMutants(0);
	if (!Expect("solved flight displacement supplies velocity and continuing playback survives tick wrap",
		Flight.size() == 1 && Flight.front().State.Body == First.State.Body &&
		Flight.front().State.Velocity == xr_array<f32, 3>{0.f, 50.f, 0.f} &&
		Flight.front().State.Flags == (Wire::SnapshotAirborne | 0x20) && Flight.front().Locomotion == First.Locomotion))
	{
		return false;
	}

	Mutant.Position[0] += 2.f;
	Mutant.Airborne = false;
	Mutant.Visibility = WorkerMutantVisibility::Cloaked;
	Mutant.AnimationDriven = true;
	Mutant.Locomotion = {};
	Mutant.Action = {4, .25f, &Script, 1};
	Passed &= Expect("scripted playback drives the next committed mutant observation", Commit(BeforeWrap + 2));
	const auto Action = Capture.ReadMutants(1);
	if (!Expect("root motion supplies solved velocity and its own playback, without inheriting the locomotion track",
		Action.size() == 1 && Action.front().State.Velocity == xr_array<f32, 3>{100.f, 0.f, 0.f} &&
		Action.front().State.Flags == 0x10 && Action.front().State.Body == First.State.Body &&
		Action.front().RootMotion == Wire::SnapshotRootMotion::AnimationDriven &&
		Action.front().Locomotion.SemanticId == 0 && Action.front().Action == Wire::SnapshotAnimationChannel{4, 16384, 1}))
	{
		return false;
	}

	Mutant.Position[0] += 100.f;
	++Mutant.TransformRevision;
	Mutant.Visibility = WorkerMutantVisibility::Visible;
	++Mutant.Action.PlaybackGeneration;
	Passed &= Expect("a reveal and reused playback slot retain the life but restart the motion",
		Commit(BeforeWrap + 3) && Capture.ReadMutants(2).size() == 1 &&
		Capture.ReadMutants(2).front().State.Flags == 0 && Capture.ReadMutants(2).front().State.Body == First.State.Body &&
		Capture.ReadMutants(2).front().State.Velocity == xr_array<f32, 3>{} &&
		Capture.ReadMutants(2).front().Action.StartTick == 2);

	Mutant.Position[0] += 1.f;
	Passed &= Expect("the first regular step after a forced transform resumes velocity",
		Commit(BeforeWrap + 4) && Capture.ReadMutants(3).size() == 1 &&
		Capture.ReadMutants(3).front().State.Velocity == xr_array<f32, 3>{50.f, 0.f, 0.f});
	Mutant.Alive = false;
	Mutant.Visibility = WorkerMutantVisibility::Hidden;
	Passed &= Expect("a committed death retains the corpse and clears living presentation hints",
		Commit(BeforeWrap + 5) && Capture.ReadMutants(4).size() == 1 &&
		Capture.ReadMutants(4).front().State.Flags == Wire::SnapshotMutantDead &&
		Capture.ReadMutants(4).front().State.Body == First.State.Body &&
		Capture.ReadMutants(4).front().Action.SemanticId == 0);
	Mutant.Alive = true;
	Passed &= Expect("the old birth stays dead until removed", Commit(BeforeWrap + 6) &&
		Capture.ReadMutants(5).size() == 1 && Capture.ReadMutants(5).front().IsDead() &&
		Capture.Commit(BeforeWrap + 7, {}, {}) && Capture.ReadMutants(6).empty());

	++Mutant.Life.Birth;
	Mutant.Profile = {13, 15};
	return Expect("slot reuse starts an independent life and playback",
		Commit(BeforeWrap + 8) && Capture.ReadMutants(7).size() == 1 && !Capture.ReadMutants(7).front().IsDead() &&
		Capture.ReadMutants(7).front().State.Body == EntityRef{61, 9, 9} &&
		Capture.ReadMutants(7).front().State.BodyProfileId == 13 && Capture.ReadMutants(7).front().Action.StartTick == 7) && Passed;
}

bool CheckMixedNativeNpcCommitIsAtomic()
{
	WorkerNpcCapture Capture;
	auto Stalker = ObserveStalker();
	WorkerMutantObservation Mutant{.Life = {61, 8}, .Profile = {12, 14}};
	const auto Commit = [&](u64 Tick) { return Capture.Commit(Tick, xr_span(&Stalker, 1), xr_span(&Mutant, 1)); };
	if (!Expect("a valid mixed capture can be committed", Commit(10) &&
		Capture.ReadStalkers(10).size() == 1 && Capture.ReadMutants(10).size() == 1))
	{
		return false;
	}
	const auto OriginalStalker = Capture.ReadStalkers(10).front();
	const auto OriginalMutant = Capture.ReadMutants(10).front();
	Stalker.Position[0] += 1.f;
	Mutant.Life.Id = Stalker.Life.Id;
	bool Passed = Expect("duplicate slots across NPC types leave the preceding image available", !Commit(11) &&
		Capture.ReadStalkers(10).size() == 1 && Capture.ReadStalkers(10).front() == OriginalStalker &&
		Capture.ReadMutants(10).size() == 1 && Capture.ReadMutants(10).front() == OriginalMutant &&
		Capture.ReadStalkers(11).empty() && Capture.ReadMutants(11).empty());
	Mutant.Life.Id = 61;
	Mutant.BodyRoll = std::numeric_limits<f32>::infinity();
	Passed &= Expect("invalid native angles leave the preceding image available", !Commit(11) &&
		Capture.ReadStalkers(10).size() == 1 && Capture.ReadMutants(10).size() == 1);
	Mutant.BodyRoll = 0.f;
	Mutant.Position[0] = 4.f;
	Stalker.Velocity[2] = std::numeric_limits<f32>::infinity();
	Passed &= Expect("a rejected stalker also leaves a valid staged mutant and the completed tick untouched",
		!Commit(11) && Capture.ReadStalkers(10).size() == 1 && Capture.ReadStalkers(10).front() == OriginalStalker &&
		Capture.ReadMutants(10).size() == 1 && Capture.ReadMutants(10).front() == OriginalMutant &&
		Capture.ReadMutants(11).empty());
	xr_array<WorkerStalkerObservation, MaxWorkerNpcs> Stalkers{};
	for (u16 Index = 0; Index < Stalkers.size(); ++Index)
	{
		Stalkers[Index] = ObserveStalker({static_cast<u16>(100 + Index), Index + u64{1}});
	}
	Passed &= Expect("the roster limit applies across both types", !Capture.Commit(11, Stalkers, xr_span(&Mutant, 1)));
	Passed &= Expect("the rejected tick can be retried at the shared limit",
		Capture.Commit(11, xr_span(Stalkers).first(MaxWorkerNpcs - 1), xr_span(&Mutant, 1)) &&
		Capture.ReadStalkers(11).size() == MaxWorkerNpcs - 1 && Capture.ReadMutants(11).size() == 1 &&
		!Capture.Commit(11, {}, {}) && !Capture.Commit(10, {}, {}));

	Mutant.Position[0] += 10.f;
	return Expect("a missing tick leaves the first new solved velocity unknown",
		Capture.Commit(13, {}, xr_span(&Mutant, 1)) && Capture.ReadMutants(13).size() == 1 &&
		Capture.ReadMutants(13).front().State.Velocity == xr_array<f32, 3>{}) && Passed;
}

bool CheckInvalidStalkerCaptureIsAtomic()
{
	WorkerStalkerCapture Capture;
	auto Native = ObserveStalker();
	if (!Expect("a valid first capture can be committed", Capture.Commit(1, xr_span(&Native, 1))))
	{
		return false;
	}
	auto Invalid = ObserveStalker({41, 5});
	Invalid.Position[0] = std::numeric_limits<f32>::infinity();
	xr_array InvalidRoster{Native, Invalid};
	xr_array<WorkerStalkerObservation, MaxWorkerStalkers + 1> Overflow{};
	for (u16 Index = 0; Index < Overflow.size(); ++Index)
	{
		Overflow[Index] = ObserveStalker({static_cast<u16>(100 + Index), u64(1000) + Index});
	}
	const auto Prior = Capture.Read(1).front();
	Native.Position[0] = 10;
	InvalidRoster.front() = Native;
	bool Passed = Expect("non-finite pose and over-capacity captures leave the previous image and tick intact",
		!Capture.Commit(2, InvalidRoster) && !Capture.Commit(2, Overflow) && Capture.Read(2).empty() &&
		Capture.Read(1).size() == 1 && Capture.Read(1).front() == Prior);
	InvalidRoster[1] = ObserveStalker({Native.Life.Id, Native.Life.Birth + 1});
	Passed &= Expect("the same object slot cannot appear twice in a commit", !Capture.Commit(2, InvalidRoster));
	InvalidRoster[1] = ObserveStalker({41, u64(1) << 32});
	Passed &= Expect("a birth outside the wire's range is rejected without narrowing", !Capture.Commit(2, InvalidRoster));
	Native.Action = {5, std::numeric_limits<f32>::quiet_NaN(), &Prior, 1};
	Passed &= Expect("invalid optional animation does not suppress a valid body or require a new tick",
		Capture.Commit(2, xr_span(&Native, 1)) && Capture.Read(2).size() == 1 &&
		Capture.Read(2).front().Action.SemanticId == 0 && !Capture.Commit(2, {}) && !Capture.Commit(1, {}));
	Passed &= Expect("the complete configured roster limit fits without dropping any valid birth",
		Capture.Commit(3, xr_span(Overflow).first(MaxWorkerStalkers)) && Capture.Read(3).size() == MaxWorkerStalkers);
	return Passed;
}

bool CheckMapGameplayWire()
{
	using namespace Multiplayer;
	const MapGameplayKey Key{Survivor.World, Swamps, 42};
	xr_array<MapGameplayInput, MaxWorkerSurvivors + 1> Inputs{};
	MapGameplayCapture Capture{7, u16(-1), MaxWorkerSurvivors};
	for (u8 Index = 0; Index < MaxWorkerSurvivors; ++Index)
	{
		const MapActor Actor{100u + Index, 33, {Index, 123, 14}};
		Inputs[Index] = {Actor, 5, {Index, 9, -127, 127, 42, -16384, PlayerHeldButtonMask}};
		Capture.Roster[Index] = {Actor, {7, {1, 2, static_cast<f32>(Index)}, {4, 5, 6}, .5f, -.25f, Index, Index != 1}};
	}
	Capture.StalkerCount = MaxWorkerStalkers;
	for (u16 Index = 0; Index < MaxWorkerStalkers; ++Index)
	{
		Capture.PublicStalkers[Index] = SampleStalker(Index);
	}
	const auto Commands = xr_span(Inputs).first(MaxWorkerSurvivors);
	const auto Request = EncodeMapGameplayRequest(Key, Commands);
	const auto Response = EncodeMapGameplayReply({Key, Capture});
	bool Passed = Expect("a full public roster fits alongside all 16 private worker samples",
		Request && Request->Size == MaxMapGameplayInputBytes && Response &&
		Response->Size == MaxWorkerSurvivors * MapActorSampleSize + MaxWorkerStalkers * Wire::StalkerCombatantRecordSize);
	if (!Request || !Response)
	{
		return false;
	}
	const auto Header = DecodeMapGameplayRequest(Request->Header);
	const auto Accepted = Header ? DecodeMapGameplayInputs(*Header, Request->Payload()) : std::nullopt;
	const auto Result = Header ? DecodeMapGameplayReply(Response->Header, *Header, Response->Payload()) : std::nullopt;
	Passed &= Expect("the complete map identity, every input and the shared capture tick survive the wire",
		Header && Header->Key == Key && Header->InputCount == MaxWorkerSurvivors &&
		Accepted && std::ranges::equal(*Accepted, Commands) && Result && Result->Capture &&
		Result->Capture->Tick == 7 && Result->Capture->StagedInputs == u16(-1) &&
		std::ranges::equal(Result->Capture->Actors(), Capture.Actors()) &&
		std::ranges::equal(Result->Capture->Stalkers(), Capture.Stalkers()));
	if (!Header)
	{
		return false;
	}
	Passed &= Expect("input count, payload length, pending identity and staged mask are bounded",
		!EncodeMapGameplayRequest(Key, Inputs) &&
		!DecodeMapGameplayInputs(*Header, Request->Payload().first(Request->Size - 1)) &&
		!DecodeMapGameplayReply(Response->Header, *Header, Response->Payload().first(Response->Size - 1)) &&
		!MapGameplayReplySize(Response->Header, {{Key.World, Key.Worker, Key.RequestId + 1}, Header->InputCount}) &&
		!MapGameplayReplySize(Response->Header, {Key, 15}));
	auto WrongHeader = Request->Header;
	WrongHeader[7] = MaxWorkerSurvivors + 1;
	auto Duplicate = *Request;
	std::ranges::copy(Request->Payload().first(MapGameplayInputSize), Duplicate.Bytes.begin() + MapGameplayInputSize);
	Passed &= Expect("corrupt counts and duplicate commands for the same survivor are rejected",
		!DecodeMapGameplayRequest(WrongHeader) && !DecodeMapGameplayInputs(*Header, Duplicate.Payload()));
	auto WrongStalkers = Response->Header;
	WrongStalkers[46] = MaxWorkerStalkers + 1;
	auto InvalidStalker = Capture;
	InvalidStalker.PublicStalkers[0].AnimationProfileId = 0;
	auto RequestWithStalkers = Request->Header;
	RequestWithStalkers[46] = 1;
	Passed &= Expect("only completed replies can carry a bounded list of valid stalker records",
		!MapGameplayReplySize(WrongStalkers, *Header) && !EncodeMapGameplayReply({Key, InvalidStalker}) &&
		!DecodeMapGameplayRequest(RequestWithStalkers));
	auto Mixed = Capture;
	++Mixed.Roster[1].State.Tick;
	auto NonFinite = Capture;
	NonFinite.Roster[1].State.Position[0] = std::numeric_limits<f32>::quiet_NaN();
	const auto BadSample = EncodeMapGameplayReply({Key, NonFinite});
	Passed &= Expect("mixed ticks and non-finite poses cannot form a map capture",
		!EncodeMapGameplayReply({Key, Mixed}) &&
		(!BadSample || !DecodeMapGameplayReply(BadSample->Header, *Header, BadSample->Payload())));
	const auto Empty = EncodeMapGameplayReply({Key, MapGameplayCapture{0}});
	const auto Rejection = EncodeMapGameplayReply({Key, {}});
	const auto EmptyCapture = Empty ? DecodeMapGameplayReply(Empty->Header, {Key, 0}, Empty->Payload()) : std::nullopt;
	const auto Rejected = Rejection ? DecodeMapGameplayReply(Rejection->Header, {Key, 0}, Rejection->Payload()) : std::nullopt;
	Passed &= Expect("an empty capture at tick zero differs from a rejected request",
		EmptyCapture && EmptyCapture->Capture && EmptyCapture->Capture->Actors().empty() && Rejected && !Rejected->Capture);
	return Passed;
}

bool CheckMixedNpcReply()
{
	using namespace Multiplayer;
	const MapGameplayKey Key{Survivor.World, Swamps, 42};
	const MapGameplayRequest Request{Key, 0};
	MapGameplayCapture Capture{7};
	Capture.StalkerCount = 1;
	Capture.PublicStalkers[0] = SampleStalker(0);
	const auto WithoutMutant = EncodeMapGameplayReply({Key, Capture});
	const auto EmptyRequest = EncodeMapGameplayRequest(Key, {});
	if (!Expect("the existing stalker frame and request fit", WithoutMutant && EmptyRequest))
	{
		return false;
	}

	auto Mutant = SampleMutant(0);
	Mutant.State.Flags = Wire::SnapshotMutantDead;
	auto Frame = *WithoutMutant;
	Frame.Header[3] = 10;
	Frame.Header[47] = 1;
	const auto MutantOffset = Frame.Size;
	const auto Body = Wire::EncodeCombatantSnapshot(Mutant, xr_span(Frame.Bytes).subspan(MutantOffset));
	if (!Expect("the mutant fixture body fits the reply buffer", Body.has_value()))
	{
		return false;
	}
	Frame.Size += 88;
	Capture.MutantCount = 1;
	Capture.PublicMutants[0] = Mutant;
	const auto Decoded = DecodeMapGameplayReply(Frame.Header, Request, Frame.Payload());
	const auto Encoded = EncodeMapGameplayReply({Key, Capture});
	bool Passed = Expect("v10 reads the exact byte count of a stalker followed by a mutant corpse",
		MapGameplayReplySize(Frame.Header, Request) == Frame.Size && Decoded && Decoded->Capture &&
		Decoded->Capture->Tick == 7 && std::ranges::equal(Decoded->Capture->Stalkers(), Capture.Stalkers()) &&
		std::ranges::equal(Decoded->Capture->Mutants(), Capture.Mutants()));
	Passed &= Expect("mixed IPC encoding matches the fixture header and both fixed-width bodies",
		Encoded && Encoded->Header == Frame.Header && std::ranges::equal(Encoded->Payload(), Frame.Payload()));

	auto Header = EmptyRequest->Header;
	Passed &= Expect("a current request uses v10 and cannot carry a mutant count",
		Header[3] == 10 && DecodeMapGameplayRequest(Header).has_value());
	Header[47] = 1;
	Passed &= Expect("a request with a mutant count is rejected", !DecodeMapGameplayRequest(Header));
	Header[47] = 0;
	Header[3] = 9;
	auto OldReply = Frame.Header;
	OldReply[3] = 9;
	Passed &= Expect("v9 requests and replies cannot enter the v10 IPC path",
		!DecodeMapGameplayRequest(Header) && !MapGameplayReplySize(OldReply, Request));

	auto Invalid = Frame.Header;
	Invalid[46] = MaxWorkerNpcs;
	Passed &= Expect("stalkers and mutants share the same bounded capacity",
		!MapGameplayReplySize(Invalid, Request));
	Invalid = Frame.Header;
	Invalid[6] = 0;
	Invalid[46] = 0;
	Invalid[36] = 0;
	Passed &= Expect("a rejection cannot carry a mutant roster", !MapGameplayReplySize(Invalid, Request));
	Invalid = Frame.Header;
	Invalid[48] = 1;
	Passed &= Expect("the remaining reserved header bytes stay zero", !MapGameplayReplySize(Invalid, Request));
	Passed &= Expect("a short or overlong mixed payload is rejected",
		!DecodeMapGameplayReply(Frame.Header, Request, Frame.Payload().first(Frame.Size - 1)) &&
		!DecodeMapGameplayReply(Frame.Header, Request, xr_span(Frame.Bytes).first(Frame.Size + 1U)));
	Frame.Bytes[MutantOffset + 49] = Wire::SnapshotSpawnProtected;
	Capture.PublicMutants[0].State.Flags = Wire::SnapshotSpawnProtected;
	Passed &= Expect("an invalid mutant makes the whole capture unreadable and fails local encoding",
		!DecodeMapGameplayReply(Frame.Header, Request, Frame.Payload()) && !EncodeMapGameplayReply({Key, Capture}));

	Capture.MutantCount = MaxWorkerNpcs;
	for (u16 Index = 0; Index < MaxWorkerNpcs; ++Index)
	{
		Capture.PublicMutants[Index] = SampleMutant(Index);
	}
	Passed &= Expect("encoding rejects one record past the shared bound", !EncodeMapGameplayReply({Key, Capture}));
	--Capture.MutantCount;
	const auto Full = EncodeMapGameplayReply({Key, Capture});
	const auto All = Full ? DecodeMapGameplayReply(Full->Header, Request, Full->Payload()) : std::nullopt;
	Passed &= Expect("the mixed reply at capacity keeps every authored mutant",
		All && All->Capture && std::ranges::equal(All->Capture->Mutants(), Capture.Mutants()));
	return Passed;
}

class MapGameplayBackend final : public IWorkerSurvivors
{
public:
	std::optional<u32> CompletedGameplayTick() const noexcept override { return Tick; }
	xr_span<const Multiplayer::Wire::StalkerCombatantSnapshot> ReadPublicStalkers(u32 Completed) const noexcept override
	{
		return Npcs.ReadStalkers(Completed);
	}
	xr_span<const Multiplayer::Wire::MutantCombatantSnapshot> ReadPublicMutants(u32 Completed) const noexcept override
	{
		return Npcs.ReadMutants(Completed);
	}
	bool Restore(const WorkerCommand& Command, xr_span<const u8>) noexcept override
	{
		Inputs[Command.Subject.Profile - 1] = {};
		return true;
	}
	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand&) noexcept override { return SnapshotPayload{1}; }
	std::optional<Multiplayer::EntityRef> BodyFor(const WorkerCommand& Command) noexcept override
	{
		return Multiplayer::EntityRef{static_cast<u16>(Command.Subject.Profile), static_cast<u32>(Command.Lease.Generation), Command.Subject.Life};
	}
	bool ApplyGameplay(const GameplayRequest& Request, GameplayReply& Reply) noexcept override
	{
		const auto& Address = Request.Address;
		auto& Lane = Inputs[Address.Subject.Profile - 1];
		switch (Address.Operation)
		{
		case GameplayOperation::BindInput: return Address.Subject.Profile != DeadProfile && Lane.Bind(Address.ConnectionEpoch);
		case GameplayOperation::SubmitInput:
			++StageCalls;
			return Address.Subject.Profile != DeadProfile && Lane.Stage(Address.ConnectionEpoch, Request.Input, Tick);
		case GameplayOperation::ReadActor:
			Reply.Snapshot = ActorSnapshot{.Tick = Tick, .Position = {static_cast<f32>(Address.Body.ObjectId), 0, 0},
				.LastAppliedInput = Lane.LastApplied(), .Alive = Address.Subject.Profile != DeadProfile};
			return true;
		}
		return false;
	}
	bool Advance()
	{
		++Tick;
		for (auto& Lane : Inputs)
		{
			(void)Lane.Consume(Tick);
		}
		return Present ? Npcs.Commit(++FullTick, xr_span(&Stalker, 1), xr_span(&Mutant, 1)) :
			Npcs.Commit(++FullTick, {}, {});
	}
	xr_array<WorkerInputState, MaxWorkerSurvivors> Inputs;
	WorkerNpcCapture Npcs;
	WorkerStalkerObservation Stalker = ObserveStalker();
	WorkerMutantObservation Mutant{.Life = {900, 4}, .Profile = {19, 32}, .Position = {0.f, 3.f, -5.f},
		.Visibility = WorkerMutantVisibility::Hidden};
	u64 FullTick = u32(-1);
	u32 Tick = u32(-1);
	bool Present = true;
	u32 StageCalls = 0;
	u64 DeadProfile = 0;
};

bool CheckMapGameplayRouting()
{
	using namespace Multiplayer;
	const SnapshotPayload Seed{1};
	MapGameplayBackend Backend;
	WorkerEndpoint Endpoint(Swamps);
	Frame Receipt{};
	SnapshotPayload Payload;
	std::size_t Offset = 0;
	const auto Poll = [&](const Frame& Header, xr_span<const u8> Body, std::size_t Limit) {
		return Endpoint.Poll(83, [&](xr_span<u8> Output) {
			const auto Segment = Offset < FrameSize ? xr_span<const u8>(Header).subspan(Offset) : Body.subspan(Offset - FrameSize);
			const auto Count = std::min({Output.size(), Segment.size(), Limit});
			std::ranges::copy(Segment.first(Count), Output.begin());
			Offset += Count;
			return Count ? PipeRead{PipeStatus::Data, Count} : PipeRead{PipeStatus::Idle};
		}, [&](const Frame& Reply, xr_span<const u8> Bytes) {
			Receipt = Reply;
			Payload.assign(Bytes.begin(), Bytes.end());
			return true;
		}, Backend);
	};
	const auto Send = [&](const Frame& Header, xr_span<const u8> Body = {}) {
		Offset = 0;
		const auto First = Poll(Header, Body, FrameSize);
		return First == WorkerPoll::Waiting ? Poll(Header, Body, Body.size()) : First;
	};
	const auto Grant = [&](u32 Profile, u64 Generation = 1) {
		return WorkerCommand{{Survivor.World, Profile, 1}, 0, WorkerOperation::Activate, {Swamps, Generation}, 0, 1};
	};
	const auto Bind = [&](const WorkerCommand& Activation, u32 Epoch) {
		const GameplayAddress Address{Activation.Subject, Activation.Lease, *Backend.BodyFor(Activation), Epoch, 1, GameplayOperation::BindInput};
		return Send(EncodeGameplayRequest({Address})) == WorkerPoll::Replied &&
			DecodeGameplayReply(Receipt, Address, Payload) == GameplayReply{Address, true};
	};
	bool Passed = true;
	xr_array<MapGameplayInput, MaxWorkerSurvivors> Inputs{};
	for (u32 Profile = 1; Profile <= MaxWorkerSurvivors; ++Profile)
	{
		const auto Activation = Grant(Profile);
		Passed &= Expect("the full map roster can activate", Send(EncodeCommand(Activation, 1), Seed) == WorkerPoll::Replied &&
			Bind(Activation, Profile));
		Inputs[Profile - 1] = {{Profile, 1, *Backend.BodyFor(Activation)}, Profile, {Profile - 1, 0, 127, 0, 0, 0, 0}};
	}
	const MapGameplayKey Key{Survivor.World, Swamps, 12};
	for (const MapGameplayKey Stale : {
		MapGameplayKey{{Key.World.ServerSession, Key.World.WorldEpoch + 1}, Key.Worker, 11},
		MapGameplayKey{Key.World, {Key.Worker.Map, Key.Worker.Incarnation + 1}, 11}})
	{
		const auto Packet = EncodeMapGameplayRequest(Stale, xr_span(Inputs).first(1));
		const auto Rejection = Packet && Send(Packet->Header, Packet->Payload()) == WorkerPoll::Replied
			? DecodeMapGameplayReply(Receipt, {Stale, 1}, Payload) : std::nullopt;
		Passed &= Expect("a request for a stale worker incarnation or world gets no input or roster access",
			Rejection && !Rejection->Capture && Backend.StageCalls == 0);
	}
	const auto Batch = EncodeMapGameplayRequest(Key, Inputs);
	if (!Expect("encode a full gameplay exchange", Batch.has_value()))
	{
		return false;
	}
	Offset = 0;
	Passed &= Expect("neither a partial header nor a partial input list stages movement",
		Poll(Batch->Header, Batch->Payload(), 17) == WorkerPoll::Waiting && Backend.StageCalls == 0);
	for (u32 PollIndex = 0; PollIndex < 7; ++PollIndex)
	{
		Passed &= Poll(Batch->Header, Batch->Payload(), 17) == WorkerPoll::Waiting;
	}
	Passed &= Expect("the partial body still has no effect", Backend.StageCalls == 0);
	Passed &= Expect("the finished batch stages once and waits for a new worker tick",
		Poll(Batch->Header, Batch->Payload(), MaxMapGameplayInputBytes) == WorkerPoll::Waiting &&
		Backend.StageCalls == MaxWorkerSurvivors && !Backend.Inputs[0].LastApplied() &&
		Poll(Batch->Header, Batch->Payload(), MaxMapGameplayInputBytes) == WorkerPoll::Waiting);
	Passed &= Expect("the tick after input staging completes the reply, including tick wrap",
		Backend.Advance() && Poll(Batch->Header, Batch->Payload(), MaxMapGameplayInputBytes) == WorkerPoll::Replied);
	auto Reply = DecodeMapGameplayReply(Receipt, {Key, MaxWorkerSurvivors}, Payload);
	Passed &= Expect("the capture contains both public NPC types and every actor's applied serial at tick zero",
		Reply && Reply->Capture && Reply->Capture->Count == MaxWorkerSurvivors && Reply->Capture->StagedInputs == u16(-1) &&
		Reply->Capture->Stalkers().size() == 1 && !Reply->Capture->Stalkers().front().IsDead() &&
		Reply->Capture->Stalkers().front().State.Body == EntityRef{40, 4, 4} &&
		Reply->Capture->Stalkers().front().State.Position == Backend.Stalker.Position &&
		Reply->Capture->Mutants().size() == 1 && Reply->Capture->Mutants().front().State.Body == EntityRef{900, 4, 4} &&
		Reply->Capture->Mutants().front().State.Position == Backend.Mutant.Position &&
		Reply->Capture->Mutants().front().Visibility() == Wire::SnapshotMutantVisibility::Hidden &&
		std::ranges::all_of(Reply->Capture->Actors(), [](const MapActorSample& Actor) {
			return Actor.State.Tick == 0 && Actor.State.LastAppliedInput == Actor.Actor.Profile - 1;
		}));
	const auto First = Grant(1);
	const WorkerCommand Fence{First.Subject, 2, WorkerOperation::Fence, First.Lease, 0, 0};
	Passed &= Expect("an active survivor can fence between batches", Send(EncodeCommand(Fence)) == WorkerPoll::Replied);
	const auto Regrant = Grant(1, 2);
	Passed &= Expect("the object ID can be reused by an actor with a newer body generation",
		Send(EncodeCommand(Regrant, 1), Seed) == WorkerPoll::Replied);
	Inputs[0].Actor.LeaseGeneration = 2; // The lease has changed, but this command carries the previous body.
	++Inputs[1].ConnectionEpoch;
	Inputs[2].Actor.LeaseGeneration = 2;
	--Inputs[3].Command.Sequence;
	++Inputs.back().Command.Sequence;
	Backend.DeadProfile = 7;
	++Inputs[6].Command.Sequence;
	const auto Mixed = EncodeMapGameplayRequest(Key, Inputs);
	if (!Mixed)
	{
		return false;
	}
	Passed &= Expect("a mix of valid, duplicate, stale and out-of-order inputs still stages valid movement",
		Send(Mixed->Header, Mixed->Payload()) == WorkerPoll::Waiting);
	Backend.Stalker.Alive = false;
	Backend.Mutant.Alive = false;
	Passed &= Expect("a death recorded while input is pending waits for the next committed tick",
		Poll(Mixed->Header, Mixed->Payload(), MaxMapGameplayInputBytes) == WorkerPoll::Waiting &&
		Backend.ReadPublicStalkers(0).size() == 1 && !Backend.ReadPublicStalkers(0).front().IsDead() &&
		Backend.ReadPublicMutants(0).size() == 1 && !Backend.ReadPublicMutants(0).front().IsDead());
	Passed &= Expect("the mixed batch replies at the next tick",
		Backend.Advance() && Poll(Mixed->Header, Mixed->Payload(), MaxMapGameplayInputBytes) == WorkerPoll::Replied);
	Reply = DecodeMapGameplayReply(Receipt, {Key, MaxWorkerSurvivors}, Payload);
	Passed &= Expect("the next worker reply carries both committed corpses under their original births",
		Reply && Reply->Capture && Reply->Capture->Stalkers().size() == 1 &&
		Reply->Capture->Stalkers().front().State.Body == EntityRef{40, 4, 4} &&
		Reply->Capture->Stalkers().front().IsDead() && Reply->Capture->Mutants().size() == 1 &&
		Reply->Capture->Mutants().front().State.Body == EntityRef{900, 4, 4} &&
		Reply->Capture->Mutants().front().IsDead() &&
		Reply->Capture->Mutants().front().Visibility() == Wire::SnapshotMutantVisibility::Visible);
	Passed &= Expect("stale entries cannot suppress valid input or make the roster omit the new body",
		Reply && Reply->Capture && Reply->Capture->StagedInputs == u16(1u << (MaxWorkerSurvivors - 1)) &&
		std::ranges::any_of(Reply->Capture->Actors(), [&](const MapActorSample& Sample) {
			return Sample.Actor.Profile == 1 && Sample.Actor.Body == *Backend.BodyFor(Regrant) &&
				Sample.Actor.LeaseGeneration == 2 && !Sample.State.LastAppliedInput;
		}) &&
		std::ranges::any_of(Reply->Capture->Actors(), [](const MapActorSample& Sample) {
			return Sample.Actor.Profile == 7 && !Sample.State.Alive;
		}));
	const WorkerCommand FinalFence{First.Subject, 3, WorkerOperation::Fence, Regrant.Lease, 0, 0};
	Passed &= Expect("fence removes the re-granted body", Send(EncodeCommand(FinalFence)) == WorkerPoll::Replied);
	const auto Sample = EncodeMapGameplayRequest(Key, {});
	if (!Sample)
	{
		return false;
	}
	Passed &= Expect("a roster-only request also waits for a new worker tick",
		Send(Sample->Header, Sample->Payload()) == WorkerPoll::Waiting);
	Backend.Present = false;
	Passed &= Expect("the roster-only request completes after the tick",
		Backend.Advance() && Poll(Sample->Header, Sample->Payload(), MaxMapGameplayInputBytes) == WorkerPoll::Replied);
	Reply = DecodeMapGameplayReply(Receipt, {Key, 0}, Payload);
	Passed &= Expect("the next capture omits the removed corpse and fenced survivor while retaining the other 15 survivors",
		Reply && Reply->Capture && Reply->Capture->Stalkers().empty() && Reply->Capture->Mutants().empty() &&
		Reply->Capture->Count == MaxWorkerSurvivors - 1 &&
		std::ranges::none_of(Reply->Capture->Actors(), [](const MapActorSample& Actor) { return Actor.Actor.Profile == 1; }));

	auto Invalid = *Batch;
	// Duplicate the second record in the final slot so valid earlier inputs are decoded first.
	const auto Second = Batch->Payload().subspan(MapGameplayInputSize, MapGameplayInputSize);
	std::ranges::copy(Second, Invalid.Bytes.begin() + (MaxWorkerSurvivors - 1) * MapGameplayInputSize);
	const auto StageCalls = Backend.StageCalls;
	Passed &= Expect("a malformed final record leaves the entire input batch unapplied",
		Send(Invalid.Header, Invalid.Payload()) == WorkerPoll::Failed && Backend.StageCalls == StageCalls);
	return Passed;
}

}

bool Run()
{
	bool Passed = CheckEncoding();
	Passed &= CheckInvalidFrames();
	Passed &= CheckPipeAndRouting();
	Passed &= CheckEndpoint();
	Passed &= CheckSnapshotPayloads();
	Passed &= CheckReplyBackpressure();
	Passed &= CheckGameplayWire();
	Passed &= CheckWorkerInput();
	Passed &= CheckGameplayRouting();
	Passed &= CheckPortalContacts();
	Passed &= CheckPortalWire();
	Passed &= CheckMapGameplayWire();
	Passed &= CheckMixedNpcReply();
	Passed &= CheckNpcProfileKeys();
	Passed &= CheckCommittedStalkerCapture();
	Passed &= CheckInvalidStalkerCaptureIsAtomic();
	Passed &= CheckCommittedMutantCapture();
	Passed &= CheckMixedNativeNpcCommitIsAtomic();
	Passed &= CheckMapGameplayRouting();
	Passed &= CoopActionIpcTests::Run();
	if (Passed)
	{
		std::puts("Co-op worker IPC checks passed");
	}
	return Passed;
}
}

