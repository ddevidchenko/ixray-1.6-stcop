#pragma once

#include "CoopWorkerIpc.h"

struct SDL_Process;
struct SDL_IOStream;

namespace Multiplayer::Coop::Ipc
{
enum class WorkerExchangeStatus { Pending, Completed, Failed };

struct WorkerExchangeProgress
{
	WorkerExchangeStatus Status;
	std::optional<WorkerExchange> Result;
};

// An owned child and its anonymous stdin/stdout pipes. Call on the serialized coordinator lane.
class WorkerProcess
{
public:
	WorkerProcess(MapWorker Worker, const char* const* Arguments, u32 GracefulStopMs = 500) noexcept;
	~WorkerProcess();
	WorkerProcess(const WorkerProcess&) = delete;
	WorkerProcess& operator=(const WorkerProcess&) = delete;

	[[nodiscard]] u64 Pid() const noexcept;
	[[nodiscard]] MapWorker Identity() const noexcept { return Worker; }
	[[nodiscard]] std::optional<WorkerExchange> Exchange(const WorkerCommand& Command, u32 TimeoutMs,
		xr_span<const u8> Payload = {}) noexcept;
	[[nodiscard]] bool BeginExchange(const WorkerCommand& Command, u32 TimeoutMs, xr_span<const u8> Payload = {}) noexcept;
	[[nodiscard]] WorkerExchangeProgress PollExchange() noexcept;
	[[nodiscard]] std::optional<int> PollExit() noexcept { return WaitForExit(0); }
	[[nodiscard]] std::optional<int> ForceStop(u32 TimeoutMs) noexcept;

private:
	[[nodiscard]] std::optional<int> WaitForExit(u32 TimeoutMs) noexcept;

	MapWorker Worker;
	u32 GracefulStopMs;
	SDL_Process* Child = nullptr;
	SDL_IOStream* Input = nullptr;
	SDL_IOStream* Output = nullptr;
	bool Failed = false;
};
}

