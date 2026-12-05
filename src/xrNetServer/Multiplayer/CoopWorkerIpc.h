#pragma once

#include "CoopMapTransfer.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"
#include <vector>

namespace Multiplayer::Coop::Ipc
{
inline constexpr std::size_t FrameSize = 82;
using Frame = xr_array<u8, FrameSize>;
// The header declares the exact number of payload bytes that follow it.
inline constexpr u16 MaxSnapshotPayload = 48 * 1024;
using SnapshotPayload = std::vector<u8>;

struct WorkerExchange
{
	WorkerReply Reply;
	SnapshotPayload Payload;
};

[[nodiscard]] Frame EncodeCommand(const WorkerCommand&, u16 PayloadSize = 0) noexcept;
[[nodiscard]] Frame EncodeReply(const WorkerReply&, u16 PayloadSize = 0) noexcept;
[[nodiscard]] u16 SnapshotSize(const Frame&) noexcept;
[[nodiscard]] std::optional<WorkerCommand> DecodeCommand(xr_span<const u8>) noexcept;
[[nodiscard]] std::optional<WorkerReply> DecodeReply(xr_span<const u8>) noexcept;
[[nodiscard]] bool ReceiveReply(MapTransfer&, MapWorker, xr_span<const u8>) noexcept;

template <class ReadSome>
[[nodiscard]] bool ReadExact(xr_span<u8> Remaining, ReadSome Read)
{
	while (!Remaining.empty())
	{
		const std::size_t Count = Read(Remaining);
		if (!Count || Count > Remaining.size())
		{
			return false;
		}
		Remaining = Remaining.subspan(Count);
	}
	return true;
}

template <class ReadSome>
[[nodiscard]] std::optional<Frame> ReadFrame(ReadSome Read)
{
	Frame Packet{};
	return ReadExact(Packet, Read) ? std::optional(Packet) : std::nullopt;
}
}

