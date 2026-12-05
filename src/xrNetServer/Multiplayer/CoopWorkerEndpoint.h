#pragma once

#include "CoopWorkerIpc.h"

namespace Multiplayer::Coop::Ipc
{
enum class PipeStatus { Idle, Data, Closed, Error };

struct PipeRead
{
	PipeStatus Status;
	std::size_t Count = 0;
};

enum class WorkerPoll { Waiting, Replied, Closed, Failed };

class WorkerEndpoint
{
public:
	explicit WorkerEndpoint(MapWorker Identity) noexcept {}

	template <class ReadSome, class WriteFrame>
	[[nodiscard]] WorkerPoll Poll(u32 ArrivalNodes, ReadSome Read, WriteFrame Write) noexcept
	{
		return WorkerPoll::Waiting;
	}
};
}
