#pragma once

#include "LocalBotMatch.h"

struct SDL_Process;

namespace Multiplayer::LocalBotMatch
{
class Process
{
	SDL_Process* Child = nullptr;
	Output Log;
	Session Match;
	std::string Player;
	std::optional<u64> StoppingSince;

	void DrainOutput();

public:
	Process() = default;
	~Process();
	Process(const Process&) = delete;
	Process& operator=(const Process&) = delete;

	const char* Start(xr_string_view Map, xr_string_view Version, xr_string_view PlayerName, u32 Count, Difficulty Level);
	void Stop();
	bool ReapStopped();
	bool Preparing() const { return !StoppingSince && Match.Preparing(); }
	bool Starting() const { return !StoppingSince && Match.Starting(); }
	u16 Port() const { return Log.Port(); }
	void JoinFinished(bool Success) { Match.JoinFinished(Success); }
	Decision Poll(bool OwnsLevel);
	std::string JoinOptions() const { return ClientOptions(Port(), Player); }
};
} // namespace Multiplayer::LocalBotMatch

