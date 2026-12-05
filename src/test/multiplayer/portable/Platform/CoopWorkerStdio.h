#pragma once

#include <csignal>
#include <cstdio>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace CoopWorkerStdio
{
inline unsigned long long ProcessId() noexcept
{
#ifdef _WIN32
	return static_cast<unsigned long long>(_getpid());
#else
	return static_cast<unsigned long long>(getpid());
#endif
}

inline bool UseBinaryStreams() noexcept
{
#ifdef _WIN32
	return _setmode(_fileno(stdin), _O_BINARY) != -1 && _setmode(_fileno(stdout), _O_BINARY) != -1;
#else
	return true;
#endif
}

inline void IgnoreBrokenPipe() noexcept
{
#ifdef SIGPIPE
	std::signal(SIGPIPE, SIG_IGN);
#endif
}
}

