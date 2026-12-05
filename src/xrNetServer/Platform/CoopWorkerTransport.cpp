#include "stdafx.h"
#include "../CoopWorkerTransport.h"

#if defined(IXR_WINDOWS) && defined(XR_MP_BUILD)
#include <algorithm>
#include <cstdio>
#include <io.h>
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

		// The engine and any libraries writing to stdout must use diagnostics instead.
		return std::fflush(stdout) == 0 && _dup2(_fileno(stderr), _fileno(stdout)) == 0 &&
			SetStdHandle(STD_OUTPUT_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stdout))));
	}

	WorkerPoll Poll(u32 ArrivalNodes, IWorkerSurvivors* Survivors) noexcept
	{
		const auto ReadSome = [this](xr_span<u8> Buffer) { return Read(Buffer); };
		const auto Write = [this](xr_span<const u8> Bytes) {
			DWORD Written = 0;
			return Bytes.empty() || (WriteFile(Output, Bytes.data(), static_cast<DWORD>(Bytes.size()), &Written, nullptr) && Written == Bytes.size());
		};
		if (Survivors)
		{
			return Endpoint.Poll(ArrivalNodes, ReadSome, [&](const Frame& Reply, xr_span<const u8> Payload) {
				return Write(Reply) && Write(Payload);
			}, *Survivors);
		}
		return Endpoint.Poll(ArrivalNodes, ReadSome, [&](const Frame& Reply) { return Write(Reply); });
	}

private:
	static PipeRead ReadFailure() noexcept
	{
		const auto Error = GetLastError();
		return {Error == ERROR_BROKEN_PIPE || Error == ERROR_PIPE_NOT_CONNECTED ? PipeStatus::Closed : PipeStatus::Error};
	}

	PipeRead Read(xr_span<u8> Buffer) noexcept
	{
		DWORD Available = 0;
		if (!PeekNamedPipe(Input, nullptr, 0, nullptr, &Available, nullptr))
		{
			return ReadFailure();
		}
		if (!Available)
		{
			return {PipeStatus::Idle};
		}
		DWORD Count = 0;
		if (!ReadFile(Input, Buffer.data(), std::min(static_cast<DWORD>(Buffer.size()), Available), &Count, nullptr))
		{
			return ReadFailure();
		}
		return {Count ? PipeStatus::Data : PipeStatus::Closed, Count};
	}

	WorkerEndpoint Endpoint;
	HANDLE Input = nullptr;
	HANDLE Output = nullptr;
};

std::optional<NativeWorkerTransport> g_NativeWorkerTransport;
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
