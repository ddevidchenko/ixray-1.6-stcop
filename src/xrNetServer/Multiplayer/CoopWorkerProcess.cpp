#include "CoopWorkerProcess.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_timer.h>

namespace Multiplayer::Coop::Ipc
{
WorkerProcess::WorkerProcess(MapWorker Worker, const char* const* Arguments, u32 GracefulStopMs) noexcept
	: Worker(Worker), GracefulStopMs(GracefulStopMs)
{
	if (Worker.Incarnation && Arguments && Arguments[0])
	{
		Child = SDL_CreateProcess(Arguments, true);
	}
	if (Child)
	{
		Input = SDL_GetProcessInput(Child);
		Output = SDL_GetProcessOutput(Child);
	}
	Failed = !Input || !Output;
}

WorkerProcess::~WorkerProcess()
{
	if (!Child)
	{
		return;
	}
	if (Input)
	{
		SDL_CloseIO(Input); // EOF requests a normal shutdown of the worker.
	}
	if (!WaitForExit(GracefulStopMs))
	{
		(void)ForceStop(5000);
	}
	SDL_DestroyProcess(Child);
}

u64 WorkerProcess::Pid() const noexcept
{
	if (!Child)
	{
		return 0;
	}
	const auto Value = SDL_GetNumberProperty(SDL_GetProcessProperties(Child), SDL_PROP_PROCESS_PID_NUMBER, 0);
	return Value > 0 ? static_cast<u64>(Value) : 0;
}

std::optional<Frame> WorkerProcess::Exchange(const WorkerCommand& Command, u32 TimeoutMs) noexcept
{
	if (Failed || Command.Lease.Worker != Worker || TimeoutMs == 0)
	{
		return {};
	}
	const u64 Deadline = SDL_GetTicks() + TimeoutMs;
	const auto Packet = EncodeCommand(Command);
	auto Remaining = xr_span<const u8>(Packet);
	while (!Remaining.empty())
	{
		const auto Count = SDL_WriteIO(Input, Remaining.data(), Remaining.size());
		Remaining = Remaining.subspan(Count);
		if (Remaining.empty())
		{
			break;
		}
		if (SDL_GetIOStatus(Input) != SDL_IO_STATUS_NOT_READY || SDL_GetTicks() >= Deadline)
		{
			Failed = true;
			return {};
		}
		SDL_Delay(1);
	}
	const auto Reply = ReadFrame([&](xr_span<u8> Buffer) -> std::size_t {
		while (SDL_GetTicks() < Deadline)
		{
			const auto Count = SDL_ReadIO(Output, Buffer.data(), Buffer.size());
			if (Count || SDL_GetIOStatus(Output) != SDL_IO_STATUS_NOT_READY)
			{
				return Count;
			}
			SDL_Delay(1);
		}
		return 0;
	});
	const auto Decoded = Reply ? DecodeReply(*Reply) : std::nullopt;
	if (!Decoded || Decoded->Command != Command)
	{
		Failed = true;
		return {};
	}
	return Reply;
}

std::optional<WorkerExchange> WorkerProcess::Exchange(const WorkerCommand& Command, u32 TimeoutMs, xr_span<const u8>) noexcept
{
	const auto Frame = Exchange(Command, TimeoutMs);
	const auto Reply = Frame ? DecodeReply(*Frame) : std::nullopt;
	return Reply ? std::optional(WorkerExchange{*Reply, {}}) : std::nullopt;
}

std::optional<int> WorkerProcess::ForceStop(u32 TimeoutMs) noexcept
{
	Failed = true;
	if (!Child)
	{
		return {};
	}
	if (const auto Exited = WaitForExit(0))
	{
		return Exited;
	}
	if (!SDL_KillProcess(Child, true))
	{
		return WaitForExit(0);
	}
	return WaitForExit(TimeoutMs);
}

std::optional<int> WorkerProcess::WaitForExit(u32 TimeoutMs) noexcept
{
	const u64 Deadline = SDL_GetTicks() + TimeoutMs;
	for (;;)
	{
		int ExitCode = 0;
		if (SDL_WaitProcess(Child, false, &ExitCode))
		{
			return ExitCode;
		}
		if (SDL_GetTicks() >= Deadline)
		{
			return {};
		}
		SDL_Delay(1);
	}
}
}

