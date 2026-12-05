#include "stdafx.h"
#include "../CoopWorkerTransport.h"

#if defined(IXR_WINDOWS) && defined(XR_MP_BUILD)
#include <algorithm>
#include <cstdio>
#include <io.h>
#include <psapi.h>
#endif

namespace Multiplayer::Coop::Ipc
{
#if defined(IXR_WINDOWS) && defined(XR_MP_BUILD)
namespace
{
class NativeWorkerTransport
{
public:
	explicit NativeWorkerTransport(MapWorker Identity) noexcept : Endpoint(Identity) {}
	~NativeWorkerTransport()
	{
		if (Input)
		{
			CloseHandle(Input);
		}
		if (Output)
		{
			CloseHandle(Output);
		}
	}

	bool Open() noexcept
	{
		const auto Process = GetCurrentProcess();
		const auto Stdin = GetStdHandle(STD_INPUT_HANDLE);
		const auto Stdout = GetStdHandle(STD_OUTPUT_HANDLE);
		if (GetFileType(Stdin) != FILE_TYPE_PIPE || GetFileType(Stdout) != FILE_TYPE_PIPE ||
			!DuplicateHandle(Process, Stdin, Process, &Input, 0, FALSE, DUPLICATE_SAME_ACCESS) ||
			!DuplicateHandle(Process, Stdout, Process, &Output, 0, FALSE, DUPLICATE_SAME_ACCESS))
		{
			return false;
		}

		// SDL uses the same mode for the write end of the coordinator's anonymous stdin pipe.
		DWORD Mode = PIPE_NOWAIT;
		if (!SetNamedPipeHandleState(Output, &Mode, nullptr, nullptr))
		{
			return false;
		}

		// The engine and any libraries writing to stdout must use diagnostics instead.
		return std::fflush(stdout) == 0 && _dup2(_fileno(stderr), _fileno(stdout)) == 0 &&
			SetStdHandle(STD_OUTPUT_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stdout))));
	}

	WorkerPoll Poll(u32 ArrivalNodes, IWorkerSurvivors* Survivors) noexcept
	{
		if (!Reply.HasReply())
		{
			const auto ReadSome = [this](xr_span<u8> Buffer) { return Read(Buffer); };
			const auto Queue = [this](const Frame& Header, xr_span<const u8> Payload) { return Reply.Queue(Header, Payload); };
			const auto Result = Survivors
				? Endpoint.Poll(ArrivalNodes, ReadSome, Queue, *Survivors)
				: Endpoint.Poll(ArrivalNodes, ReadSome, [&](const Frame& Header) { return Queue(Header, {}); });
			if (Result != WorkerPoll::Replied)
			{
				return Result;
			}
		}
		return Reply.Flush([this](xr_span<const u8> Bytes) { return Write(Bytes); });
	}

private:
	static PipeRead PipeFailure() noexcept
	{
		const auto Error = GetLastError();
		return {Error == ERROR_BROKEN_PIPE || Error == ERROR_PIPE_NOT_CONNECTED ? PipeStatus::Closed : PipeStatus::Error};
	}

	PipeRead Read(xr_span<u8> Buffer) noexcept
	{
		DWORD Available = 0;
		if (!PeekNamedPipe(Input, nullptr, 0, nullptr, &Available, nullptr))
		{
			return PipeFailure();
		}
		if (!Available)
		{
			return {PipeStatus::Idle};
		}
		DWORD Count = 0;
		if (!ReadFile(Input, Buffer.data(), std::min(static_cast<DWORD>(Buffer.size()), Available), &Count, nullptr))
		{
			return PipeFailure();
		}
		return {Count ? PipeStatus::Data : PipeStatus::Closed, Count};
	}

	PipeRead Write(xr_span<const u8> Bytes) noexcept
	{
		DWORD Count = 0;
		if (WriteFile(Output, Bytes.data(), static_cast<DWORD>(Bytes.size()), &Count, nullptr))
		{
			return {Count ? PipeStatus::Data : PipeStatus::Idle, Count};
		}
		return PipeFailure();
	}

	WorkerEndpoint Endpoint;
	WorkerReplyBuffer Reply;
	HANDLE Input = nullptr;
	HANDLE Output = nullptr;
};

std::optional<NativeWorkerTransport> g_NativeWorkerTransport;

u64 FileTimeTicks(FILETIME Time) noexcept
{
	return (static_cast<u64>(Time.dwHighDateTime) << 32) | Time.dwLowDateTime;
}
}
#endif

bool OpenNativeWorkerTransport(MapWorker Identity) noexcept
{
#if defined(IXR_WINDOWS) && defined(XR_MP_BUILD)
	if (!Identity.Incarnation || g_NativeWorkerTransport)
	{
		return false;
	}
	if (g_NativeWorkerTransport.emplace(Identity).Open())
	{
		return true;
	}
	g_NativeWorkerTransport.reset();
#endif
	return false;
}

bool NativeWorkerTransportOpen() noexcept
{
#if defined(IXR_WINDOWS) && defined(XR_MP_BUILD)
	return g_NativeWorkerTransport.has_value();
#else
	return false;
#endif
}

std::optional<NativeWorkerStartupMetrics> ReadNativeWorkerStartupMetrics() noexcept
{
#if defined(IXR_WINDOWS) && defined(XR_MP_BUILD)
	if (!NativeWorkerTransportOpen())
	{
		return {};
	}
	FILETIME ReadyTime;
	GetSystemTimeAsFileTime(&ReadyTime);
	const auto Process = GetCurrentProcess();
	FILETIME CreationTime;
	FILETIME ExitTime;
	FILETIME KernelTime;
	FILETIME UserTime;
	PROCESS_MEMORY_COUNTERS Memory{.cb = sizeof(PROCESS_MEMORY_COUNTERS)};
	if (!GetProcessTimes(Process, &CreationTime, &ExitTime, &KernelTime, &UserTime) ||
		!GetProcessMemoryInfo(Process, &Memory, Memory.cb))
	{
		return {};
	}
	const u64 Started = FileTimeTicks(CreationTime);
	const u64 Ready = FileTimeTicks(ReadyTime);
	constexpr u64 TicksPerMillisecond = 10000;
	if (Ready <= Started || Ready - Started < TicksPerMillisecond)
	{
		return {};
	}
	return NativeWorkerStartupMetrics{GetCurrentProcessId(), (Ready - Started) / TicksPerMillisecond,
		Memory.WorkingSetSize, Memory.PeakWorkingSetSize};
#else
	return {};
#endif
}

WorkerPoll PollNativeWorkerTransport(u32 ArrivalNodes, IWorkerSurvivors* Survivors) noexcept
{
#if defined(IXR_WINDOWS) && defined(XR_MP_BUILD)
	if (g_NativeWorkerTransport)
	{
		return g_NativeWorkerTransport->Poll(ArrivalNodes, Survivors);
	}
#endif
	return WorkerPoll::Failed;
}
}
