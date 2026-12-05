#pragma once

#include "CoopWorkerProcess.h"

namespace Multiplayer::Coop
{
struct WorkerIpcFailure
{
	std::optional<int> ExitCode;
};

using WorkerIpcUpdate = std::variant<Ipc::WorkerExchange, Ipc::GameplayReply, Ipc::MapGameplayReply, WorkerIpcFailure>;

struct MapGameplayIpcTiming
{
	u64 Samples = 0;
	u64 TotalNs = 0;
	u64 MaxNs = 0;

	bool operator==(const MapGameplayIpcTiming&) const = default;
};

// Owns one worker's exchange slot. Poll once per coordinator pass without waiting on the child.
class WorkerIpcPump
{
public:
	WorkerIpcPump(MapWorker Identity, const char* const* Arguments, u32 GracefulStopMs = 500) noexcept;

	[[nodiscard]] MapWorker Identity() const noexcept { return Process.Identity(); }
	[[nodiscard]] u64 Pid() const noexcept { return Process.Pid(); }
	[[nodiscard]] bool IsOpen() const noexcept { return Process.IsOpen(); }
	[[nodiscard]] MapGameplayIpcTiming MapGameplayTiming() const noexcept { return Timing; }
	[[nodiscard]] bool Busy() const noexcept { return Pending != Operation::None; }
	[[nodiscard]] bool BeginExchange(const WorkerCommand&, u32 TimeoutMs, xr_span<const u8> Payload = {}) noexcept;
	[[nodiscard]] bool BeginGameplay(const Ipc::GameplayRequest&, u32 TimeoutMs) noexcept;
	[[nodiscard]] bool BeginMapGameplay(Ipc::MapGameplayKey, xr_span<const Ipc::MapGameplayInput>, u32 TimeoutMs,
		Ipc::MapActionBatch = {}) noexcept;
	[[nodiscard]] std::optional<WorkerIpcUpdate> Poll() noexcept;
	[[nodiscard]] std::optional<int> PollExit() noexcept { return Process.PollExit(); }
	[[nodiscard]] std::optional<int> Terminate() noexcept;
	void RequestStop() noexcept;
	[[nodiscard]] std::optional<int> Stop() noexcept;

private:
	enum class Operation { None, Transfer, Gameplay, MapGameplay };

	template<class Progress>
	std::optional<WorkerIpcUpdate> Finish(Progress Reply) noexcept;
	WorkerIpcUpdate Fail(std::optional<int> ExitCode) noexcept;

	Ipc::WorkerProcess Process;
	Operation Pending = Operation::None;
	MapGameplayIpcTiming Timing;
	u64 MapGameplayStartNs = 0;
};
}
