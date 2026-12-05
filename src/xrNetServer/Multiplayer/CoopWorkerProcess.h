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

	void RequestStop() noexcept;
	[[nodiscard]] std::optional<int> Stop() noexcept;
	[[nodiscard]] bool IsOpen() const noexcept { return !Failed; }
	[[nodiscard]] u64 Pid() const noexcept;
	[[nodiscard]] MapWorker Identity() const noexcept { return Worker; }
	[[nodiscard]] std::optional<WorkerExchange> Exchange(const WorkerCommand& Command, u32 TimeoutMs,
		xr_span<const u8> Payload = {}) noexcept;
	[[nodiscard]] bool BeginExchange(const WorkerCommand& Command, u32 TimeoutMs, xr_span<const u8> Payload = {}) noexcept;
	[[nodiscard]] WorkerExchangeProgress PollExchange() noexcept;
	[[nodiscard]] std::optional<int> PollExit() noexcept { return WaitForExit(0); }
	[[nodiscard]] std::optional<int> ForceStop(u32 TimeoutMs) noexcept;

private:
	struct PendingExchange
	{
		WorkerCommand Command;
		u64 Deadline;
		SnapshotPayload Outbound;
		std::size_t Sent = 0;
		Frame ReplyHeader{};
		std::size_t Received = 0;
		std::optional<WorkerExchange> Reply{};
	};

	[[nodiscard]] WorkerExchangeProgress FailExchange() noexcept;
	[[nodiscard]] std::optional<int> WaitForExit(u32 TimeoutMs) noexcept;

	MapWorker Worker;
	u32 GracefulStopMs;
	SDL_Process* Child = nullptr;
	SDL_IOStream* Input = nullptr;
	SDL_IOStream* Output = nullptr;
	bool Failed = false;
	std::optional<PendingExchange> Pending;
};
}

