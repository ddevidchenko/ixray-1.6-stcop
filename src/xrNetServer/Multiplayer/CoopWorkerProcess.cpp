#include "CoopWorkerProcess.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_timer.h>

#include <utility>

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
	if (Command.Lease.Worker != Worker || Payload.size() > MaxSnapshotPayload)
	{
		return false;
	}
	const auto Header = EncodeCommand(Command, static_cast<u16>(Payload.size()));
	return DecodeCommand(Header) && BeginPacket(Command, TimeoutMs, Header, Payload);
}

bool WorkerProcess::BeginGameplay(const GameplayRequest& Request, u32 TimeoutMs) noexcept
{
	const auto Header = EncodeGameplayRequest(Request);
	return Request.Address.Lease.Worker == Worker && DecodeGameplayRequest(Header) &&
		BeginPacket(Request.Address, TimeoutMs, Header, {});
}

bool WorkerProcess::BeginMapGameplay(MapGameplayKey Key, xr_span<const MapGameplayInput> Inputs, u32 TimeoutMs,
	MapActionBatch Actions) noexcept
{
	if (Key.Worker != Worker)
	{
		return false;
	}
	const auto Packet = EncodeMapGameplayRequest(Key, Inputs, Actions);
	const auto Request = Packet ? DecodeMapGameplayRequest(Packet->Header) : std::nullopt;
	return Request && BeginPacket(*Request, TimeoutMs, Packet->Header, Packet->Payload());
}

bool WorkerProcess::BeginPacket(PendingRequest Request, u32 TimeoutMs, const Frame& Header, xr_span<const u8> Payload) noexcept
{
	if (Failed || Pending || !TimeoutMs)
	{
		return false;
	}
	try
	{
		SnapshotPayload Packet;
		Packet.reserve(FrameSize + Payload.size());
		Packet.insert(Packet.end(), Header.begin(), Header.end());
		Packet.insert(Packet.end(), Payload.begin(), Payload.end());
		Pending.emplace(PendingExchange{.Request = Request, .Deadline = SDL_GetTicks() + TimeoutMs, .Outbound = std::move(Packet)});
		return true;
	}
	catch (...)
	{
		return false;
	}
}

WorkerExchangeStatus WorkerProcess::FailExchange() noexcept
{
	Failed = true;
	Pending.reset();
	return WorkerExchangeStatus::Failed;
}

WorkerExchangeProgress WorkerProcess::PollExchange() noexcept
{
	if (!Pending || !std::holds_alternative<WorkerCommand>(Pending->Request))
	{
		return {WorkerExchangeStatus::Failed, {}};
	}
	const auto Status = PollPacket();
	if (Status != WorkerExchangeStatus::Completed)
	{
		return {Status, {}};
	}
	auto Work = std::exchange(Pending, std::nullopt);
	return {Status, WorkerExchange{*DecodeReply(Work->ReplyHeader), std::move(*Work->ReplyPayload)}};
}

GameplayExchangeProgress WorkerProcess::PollGameplay() noexcept
{
	if (!Pending || !std::holds_alternative<GameplayAddress>(Pending->Request))
	{
		return {WorkerExchangeStatus::Failed, {}};
	}
	const auto Status = PollPacket();
	if (Status != WorkerExchangeStatus::Completed)
	{
		return {Status, {}};
	}
	auto Reply = DecodeGameplayReply(Pending->ReplyHeader, std::get<GameplayAddress>(Pending->Request), *Pending->ReplyPayload);
	if (!Reply)
	{
		return {FailExchange(), {}};
	}
	Pending.reset();
	return {Status, Reply};
}

MapGameplayExchangeProgress WorkerProcess::PollMapGameplay() noexcept
{
	if (!Pending || !std::holds_alternative<MapGameplayRequest>(Pending->Request))
	{
		return {WorkerExchangeStatus::Failed, {}};
	}
	const auto Status = PollPacket();
	if (Status != WorkerExchangeStatus::Completed)
	{
		return {Status, {}};
	}
	auto Reply = DecodeMapGameplayReply(Pending->ReplyHeader, std::get<MapGameplayRequest>(Pending->Request), *Pending->ReplyPayload);
	if (!Reply)
	{
		return {FailExchange(), {}};
	}
	Pending.reset();
	return {Status, std::move(Reply)};
}

WorkerExchangeStatus WorkerProcess::PollPacket() noexcept
{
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
			return WorkerExchangeStatus::Pending;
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
	if (!Work.ReplyPayload)
	{
		const auto Header = Read(Work.ReplyHeader);
		if (!Header)
		{
			return FailExchange();
		}
		if (!*Header)
		{
			return WorkerExchangeStatus::Pending;
		}
		std::optional<u16> Size;
		if (const auto* Command = std::get_if<WorkerCommand>(&Work.Request))
		{
			if (const auto Reply = DecodeReply(Work.ReplyHeader); Reply && Reply->Command == *Command)
			{
				Size = SnapshotSize(Work.ReplyHeader);
			}
		}
		else if (const auto* Address = std::get_if<GameplayAddress>(&Work.Request))
		{
			Size = GameplayReplySize(Work.ReplyHeader, *Address);
		}
		else
		{
			Size = MapGameplayReplySize(Work.ReplyHeader, std::get<MapGameplayRequest>(Work.Request));
		}
		if (!Size)
		{
			return FailExchange();
		}
		try
		{
			Work.ReplyPayload.emplace(*Size);
		}
		catch (...)
		{
			return FailExchange();
		}
		Work.Received = 0;
	}

	const auto Body = Read(*Work.ReplyPayload);
	if (!Body)
	{
		return FailExchange();
	}
	if (!*Body)
	{
		return WorkerExchangeStatus::Pending;
	}
	return WorkerExchangeStatus::Completed;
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

