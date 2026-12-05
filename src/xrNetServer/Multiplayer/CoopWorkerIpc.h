#pragma once

#include "CoopMapTransfer.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"
#include <vector>

namespace Multiplayer::Coop::Ipc
{
inline constexpr std::size_t FrameSize = 80;
using Frame = xr_array<u8, FrameSize>;
inline constexpr u16 MaxSnapshotPayload = 48 * 1024;
using SnapshotPayload = std::vector<u8>;

struct WorkerExchange
{
	WorkerReply Reply;
	SnapshotPayload Payload;
};

[[nodiscard]] Frame EncodeCommand(const WorkerCommand&) noexcept;
[[nodiscard]] Frame EncodeReply(const WorkerReply&) noexcept;
[[nodiscard]] Frame EncodeCommand(const WorkerCommand&, u16 SnapshotSize) noexcept;
[[nodiscard]] Frame EncodeReply(const WorkerReply&, u16 SnapshotSize) noexcept;
[[nodiscard]] u16 SnapshotSize(const Frame&) noexcept;
[[nodiscard]] std::optional<WorkerCommand> DecodeCommand(xr_span<const u8>) noexcept;
[[nodiscard]] std::optional<WorkerReply> DecodeReply(xr_span<const u8>) noexcept;
[[nodiscard]] bool ReceiveReply(MapTransfer&, MapWorker, xr_span<const u8>) noexcept;

template <class ReadSome>
[[nodiscard]] std::optional<Frame> ReadFrame(ReadSome Read)
{
	Frame Packet{};
	auto Remaining = xr_span<u8>(Packet);
	while (!Remaining.empty())
	{
		const std::size_t Count = Read(Remaining);
		if (!Count || Count > Remaining.size())
		{
			return {};
		}
		Remaining = Remaining.subspan(Count);
	}
	return Packet;
}
}

