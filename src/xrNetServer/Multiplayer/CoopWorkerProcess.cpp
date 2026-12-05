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
	(void)Stop();
	SDL_DestroyProcess(Child);
}

void WorkerProcess::RequestStop() noexcept
{
	Pending.reset();
	Failed = true;
	if (Input)
	{
		SDL_CloseIO(Input); // EOF requests a normal shutdown of the worker.
		Input = nullptr;
	}
}

std::optional<int> WorkerProcess::Stop() noexcept
{
	RequestStop();
	if (const auto Exit = WaitForExit(GracefulStopMs))
	{
		return Exit;
	}
	return ForceStop(5000);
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
	if (!BeginExchange(Command, TimeoutMs, Payload))
	{
		return {};
	}
	for (;;)
	{
		auto Result = PollExchange();
		if (Result.Status != WorkerExchangeStatus::Pending)
		{
			return std::move(Result.Result);
		}
		SDL_Delay(1);
	}
}

bool WorkerProcess::BeginExchange(const WorkerCommand& Command, u32 TimeoutMs, xr_span<const u8> Payload) noexcept
{
	if (Failed || Pending || Command.Lease.Worker != Worker || !TimeoutMs || Payload.size() > MaxSnapshotPayload)
	{
		return false;
	}
	const auto Header = EncodeCommand(Command, static_cast<u16>(Payload.size()));
	if (!DecodeCommand(Header))
	{
		return false;
	}
	try
	{
		SnapshotPayload Packet;
		Packet.reserve(FrameSize + Payload.size());
		Packet.insert(Packet.end(), Header.begin(), Header.end());
		Packet.insert(Packet.end(), Payload.begin(), Payload.end());
		Pending.emplace(PendingExchange{.Command = Command, .Deadline = SDL_GetTicks() + TimeoutMs, .Outbound = std::move(Packet)});
		return true;
	}
	catch (...)
	{
		return false;
	}
}

WorkerExchangeProgress WorkerProcess::FailExchange() noexcept
{
	Failed = true;
	Pending.reset();
	return {WorkerExchangeStatus::Failed, {}};
}

WorkerExchangeProgress WorkerProcess::PollExchange() noexcept
{
	if (Failed || !Pending)
	{
		return {WorkerExchangeStatus::Failed, {}};
	}
	auto& Work = *Pending;
	if (SDL_GetTicks() >= Work.Deadline)
	{
		return FailExchange();
	}

	// SDL exposes the coordinator ends of the child pipes in nonblocking mode.
	if (Work.Sent < Work.Outbound.size())
	{
		const auto Remaining = xr_span(Work.Outbound).subspan(Work.Sent);
		const auto Sent = SDL_WriteIO(Input, Remaining.data(), Remaining.size());
		if (Sent > Remaining.size() || (!Sent && SDL_GetIOStatus(Input) != SDL_IO_STATUS_NOT_READY))
		{
			return FailExchange();
		}
		Work.Sent += Sent;
		if (Work.Sent < Work.Outbound.size())
		{
			return {WorkerExchangeStatus::Pending, {}};
		}
	}

	const auto Read = [&](xr_span<u8> Bytes) -> std::optional<bool> {
		const auto Remaining = Bytes.subspan(Work.Received);
		if (Remaining.empty())
		{
			return true;
		}
		const auto Received = SDL_ReadIO(Output, Remaining.data(), Remaining.size());
		if (Received > Remaining.size() || (!Received && SDL_GetIOStatus(Output) != SDL_IO_STATUS_NOT_READY))
		{
			return {};
		}
		Work.Received += Received;
		return Work.Received == Bytes.size();
	};
	if (!Work.Reply)
	{
		const auto Header = Read(Work.ReplyHeader);
		if (!Header)
		{
			return FailExchange();
		}
		if (!*Header)
		{
			return {WorkerExchangeStatus::Pending, {}};
		}
		const auto Reply = DecodeReply(Work.ReplyHeader);
		if (!Reply || Reply->Command != Work.Command)
		{
			return FailExchange();
		}
		try
		{
			Work.Reply.emplace(WorkerExchange{*Reply, SnapshotPayload(SnapshotSize(Work.ReplyHeader))});
		}
		catch (...)
		{
			return FailExchange();
		}
		Work.Received = 0;
	}

	const auto Body = Read(Work.Reply->Payload);
	if (!Body)
	{
		return FailExchange();
	}
	if (!*Body)
	{
		return {WorkerExchangeStatus::Pending, {}};
	}
	auto Result = std::move(Work.Reply);
	Pending.reset();
	return {WorkerExchangeStatus::Completed, std::move(Result)};
}

std::optional<int> WorkerProcess::ForceStop(u32 TimeoutMs) noexcept
{
	Failed = true;
	Pending.reset();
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
	if (!Child)
	{
		return {};
	}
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

