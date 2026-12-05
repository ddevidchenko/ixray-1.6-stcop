#include "CoopWorkerIpcPump.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <utility>

namespace Multiplayer::Coop
{
WorkerIpcPump::WorkerIpcPump(MapWorker Identity, const char* const* Arguments, u32 GracefulStopMs) noexcept
	: Process(Identity, Arguments, GracefulStopMs)
{
}

bool WorkerIpcPump::BeginExchange(const WorkerCommand& Command, u32 TimeoutMs, xr_span<const u8> Payload) noexcept
{
	if (!Process.BeginExchange(Command, TimeoutMs, Payload))
	{
		return false;
	}
	Pending = Operation::Transfer;
	return true;
}

bool WorkerIpcPump::BeginGameplay(const Ipc::GameplayRequest& Request, u32 TimeoutMs) noexcept
{
	if (!Process.BeginGameplay(Request, TimeoutMs))
	{
		return false;
	}
	Pending = Operation::Gameplay;
	return true;
}

bool WorkerIpcPump::BeginMapGameplay(Ipc::MapGameplayKey Key, xr_span<const Ipc::MapGameplayInput> Inputs, u32 TimeoutMs,
	Ipc::MapActionBatch Actions) noexcept
{
	const auto Started = SDL_GetTicksNS();
	if (!Process.BeginMapGameplay(Key, Inputs, TimeoutMs, Actions))
	{
		return false;
	}
	MapGameplayStartNs = Started;
	Pending = Operation::MapGameplay;
	return true;
}

std::optional<WorkerIpcUpdate> WorkerIpcPump::Poll() noexcept
{
	if (!IsOpen())
	{
		return {};
	}
	if (const auto ExitCode = Process.PollExit())
	{
		return Fail(ExitCode);
	}
	switch (Pending)
	{
	case Operation::Transfer: return Finish(Process.PollExchange());
	case Operation::Gameplay: return Finish(Process.PollGameplay());
	case Operation::MapGameplay:
	{
		auto Reply = Process.PollMapGameplay();
		if (Reply.Result && Reply.Result->Capture)
		{
			const u64 ElapsedNs = SDL_GetTicksNS() - MapGameplayStartNs;
			++Timing.Samples;
			Timing.TotalNs += ElapsedNs;
			Timing.MaxNs = std::max(Timing.MaxNs, ElapsedNs);
		}
		return Finish(std::move(Reply));
	}
	case Operation::None: return {};
	}
	return {};
}

template<class Progress>
std::optional<WorkerIpcUpdate> WorkerIpcPump::Finish(Progress Reply) noexcept
{
	if (Reply.Status == Ipc::WorkerExchangeStatus::Pending)
	{
		return {};
	}
	if (!Reply.Result)
	{
		return Fail(Process.PollExit());
	}
	Pending = Operation::None;
	return WorkerIpcUpdate{std::move(*Reply.Result)};
}

WorkerIpcUpdate WorkerIpcPump::Fail(std::optional<int> ExitCode) noexcept
{
	RequestStop();
	return WorkerIpcFailure{ExitCode};
}

void WorkerIpcPump::RequestStop() noexcept
{
	Pending = Operation::None;
	Process.RequestStop();
}

std::optional<int> WorkerIpcPump::Terminate() noexcept
{
	RequestStop();
	return Process.ForceStop(0);
}

std::optional<int> WorkerIpcPump::Stop() noexcept
{
	Pending = Operation::None;
	return Process.Stop();
}
}
