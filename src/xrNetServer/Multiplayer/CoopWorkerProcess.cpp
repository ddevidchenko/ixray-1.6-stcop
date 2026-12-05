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

std::optional<WorkerExchange> WorkerProcess::Exchange(const WorkerCommand& Command, u32 TimeoutMs,
	xr_span<const u8> Payload) noexcept
{
	if (Failed || Command.Lease.Worker != Worker || TimeoutMs == 0 || Payload.size() > MaxSnapshotPayload)
	{
		return {};
	}
	const auto Packet = EncodeCommand(Command, static_cast<u16>(Payload.size()));
	if (!DecodeCommand(Packet))
	{
		return {};
	}
	const u64 Deadline = SDL_GetTicks() + TimeoutMs;
	const auto Send = [&](xr_span<const u8> Remaining) {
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
				return false;
			}
			SDL_Delay(1);
		}
		return true;
	};
	const auto Read = [&](xr_span<u8> Buffer) -> std::size_t {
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
	};
	const auto Header = Send(Packet) && Send(Payload) ? ReadFrame(Read) : std::nullopt;
	const auto Reply = Header ? DecodeReply(*Header) : std::nullopt;
	if (!Reply || Reply->Command != Command)
	{
		Failed = true;
		return {};
	}
	WorkerExchange Result{*Reply, SnapshotPayload(SnapshotSize(*Header))};
	if (!ReadExact(Result.Payload, Read))
	{
		Failed = true;
		return {};
	}
	return Result;
}

bool WorkerProcess::BeginExchange(const WorkerCommand&, u32, xr_span<const u8>) noexcept
{
	return false;
}

WorkerExchangeProgress WorkerProcess::PollExchange() noexcept
{
	return {WorkerExchangeStatus::Failed, {}};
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

