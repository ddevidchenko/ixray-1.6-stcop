#include "CoopWorkerIpc.h"
#include "CoopWorkerEndpoint.h"

#include <algorithm>
#include <cstdio>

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
}

bool Run()
{
	bool Passed = CheckEncoding();
	Passed &= CheckInvalidFrames();
	Passed &= CheckPipeAndRouting();
	Passed &= CheckEndpoint();
	Passed &= CheckSnapshotPayloads();
	if (Passed)
	{
		std::puts("Co-op worker IPC checks passed");
	}
	return Passed;
}
}

