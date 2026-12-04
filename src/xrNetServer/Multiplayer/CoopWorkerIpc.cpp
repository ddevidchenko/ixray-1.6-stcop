#include "CoopWorkerIpc.h"
#include "WireEndian.h"

namespace Multiplayer::Coop::Ipc
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr xr_array<u8, 4> Signature{'C', 'M', 'W', 1};
constexpr u8 CommandKind = 1;
constexpr u8 ReplyKind = 2;

u8 OperationCode(WorkerOperation Operation) noexcept
{
	switch (Operation)
	{
	case WorkerOperation::Prepare: return 1;
	case WorkerOperation::Fence: return 2;
	case WorkerOperation::Activate: return 3;
	}
	return 0;
}

std::optional<WorkerOperation> ReadOperation(u8 Code) noexcept
{
	switch (Code)
	{
	case 1: return WorkerOperation::Prepare;
	case 2: return WorkerOperation::Fence;
	case 3: return WorkerOperation::Activate;
	default: return {};
	}
}

bool ValidCommand(const WorkerCommand& Command) noexcept
{
	if (!Command.Subject.IsBound() || !Command.Lease.Worker.Incarnation || !Command.Lease.Generation)
	{
		return false;
	}
	switch (Command.Operation)
	{
	case WorkerOperation::Prepare: return Command.Transfer && Command.Arrival && !Command.Snapshot;
	case WorkerOperation::Fence: return Command.Transfer && !Command.Arrival && !Command.Snapshot;
	case WorkerOperation::Activate: return Command.Snapshot && (Command.Transfer || !Command.Arrival);
	}
	return false;
}

Frame Encode(const WorkerCommand& Command, u8 Kind, bool Accepted, u64 FrozenSnapshot) noexcept
{
	Frame Bytes{Signature[0], Signature[1], Signature[2], Signature[3], Kind, OperationCode(Command.Operation), u8(Accepted)};
	const auto Packet = xr_span(Bytes);
	WriteLittleEndian(Packet.subspan<8, 8>(), Command.Subject.World.ServerSession);
	WriteLittleEndian(Packet.subspan<16, 4>(), Command.Subject.World.WorldEpoch);
	WriteLittleEndian(Packet.subspan<20, 8>(), Command.Subject.Profile);
	WriteLittleEndian(Packet.subspan<28, 4>(), Command.Subject.Life);
	WriteLittleEndian(Packet.subspan<32, 8>(), Command.Transfer);
	WriteLittleEndian(Packet.subspan<40, 4>(), Command.Lease.Worker.Map);
	WriteLittleEndian(Packet.subspan<44, 8>(), Command.Lease.Worker.Incarnation);
	WriteLittleEndian(Packet.subspan<52, 8>(), Command.Lease.Generation);
	WriteLittleEndian(Packet.subspan<60, 4>(), Command.Arrival);
	WriteLittleEndian(Packet.subspan<64, 8>(), Command.Snapshot);
	WriteLittleEndian(Packet.subspan<72, 8>(), FrozenSnapshot);
	return Bytes;
}

std::optional<WorkerReply> Decode(xr_span<const u8> Bytes, u8 Kind) noexcept
{
	if (Bytes.size() != FrameSize || Bytes[0] != Signature[0] || Bytes[1] != Signature[1] ||
		Bytes[2] != Signature[2] || Bytes[3] != Signature[3] || Bytes[4] != Kind || Bytes[6] > 1 || Bytes[7] != 0)
	{
		return {};
	}
	const auto Operation = ReadOperation(Bytes[5]);
	if (!Operation)
	{
		return {};
	}
	const WorkerCommand Command{
		{{ReadLittleEndian<u64>(Bytes.subspan<8, 8>()), ReadLittleEndian<u32>(Bytes.subspan<16, 4>())},
			ReadLittleEndian<u64>(Bytes.subspan<20, 8>()), ReadLittleEndian<u32>(Bytes.subspan<28, 4>())},
		ReadLittleEndian<u64>(Bytes.subspan<32, 8>()), *Operation,
		{{ReadLittleEndian<u32>(Bytes.subspan<40, 4>()), ReadLittleEndian<u64>(Bytes.subspan<44, 8>())},
			ReadLittleEndian<u64>(Bytes.subspan<52, 8>())},
		ReadLittleEndian<u32>(Bytes.subspan<60, 4>()), ReadLittleEndian<u64>(Bytes.subspan<64, 8>())
	};
	if (!ValidCommand(Command))
	{
		return {};
	}
	return WorkerReply{Command, Bytes[6] != 0, ReadLittleEndian<u64>(Bytes.subspan<72, 8>())};
}
}

Frame EncodeCommand(const WorkerCommand& Command) noexcept
{
	return Encode(Command, CommandKind, false, 0);
}

Frame EncodeReply(const WorkerReply& Reply) noexcept
{
	return Encode(Reply.Command, ReplyKind, Reply.Accepted, Reply.FrozenSnapshot);
}

std::optional<WorkerCommand> DecodeCommand(xr_span<const u8> Bytes) noexcept
{
	const auto Packet = Decode(Bytes, CommandKind);
	if (!Packet || Packet->Accepted || Packet->FrozenSnapshot)
	{
		return {};
	}
	return Packet->Command;
}

std::optional<WorkerReply> DecodeReply(xr_span<const u8> Bytes) noexcept
{
	const auto Packet = Decode(Bytes, ReplyKind);
	if (!Packet)
	{
		return {};
	}
	if (Packet->Command.Operation == WorkerOperation::Fence)
	{
		return Packet->Accepted && Packet->FrozenSnapshot ? Packet : std::nullopt;
	}
	if (Packet->FrozenSnapshot || (!Packet->Accepted && Packet->Command.Operation != WorkerOperation::Prepare))
	{
		return {};
	}
	return Packet;
}

bool ReceiveReply(MapTransfer& Transfer, MapWorker Worker, xr_span<const u8> Bytes) noexcept
{
	const auto Reply = DecodeReply(Bytes);
	return Reply && Reply->Command.Lease.Worker == Worker && Transfer.AcceptReply(*Reply);
}
}

