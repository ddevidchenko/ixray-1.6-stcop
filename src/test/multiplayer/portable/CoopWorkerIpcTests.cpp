#include "CoopWorkerIpc.h"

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
}

bool Run()
{
	bool Passed = CheckEncoding();
	Passed &= CheckInvalidFrames();
	Passed &= CheckPipeAndRouting();
	if (Passed)
	{
		std::puts("Co-op worker IPC checks passed");
	}
	return Passed;
}
}

