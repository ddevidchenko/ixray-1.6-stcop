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
		Bytes[2] == 'W' && Bytes[3] == 1 && Bytes[4] == 1 && Bytes[5] == 1 && Bytes[8] == 8 && Bytes[15] == 1);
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
}

bool Run()
{
	bool Passed = CheckEncoding();
	Passed &= CheckInvalidFrames();
	Passed &= CheckPipeAndRouting();
	Passed &= CheckEndpoint();
	if (Passed)
	{
		std::puts("Co-op worker IPC checks passed");
	}
	return Passed;
}
}

