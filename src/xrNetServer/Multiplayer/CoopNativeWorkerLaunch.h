#pragma once

#include "CoopWorkerIpc.h"

#include <string>
#include <vector>

namespace Multiplayer::Coop::Ipc
{
// Keep the argument storage alive until SDL has created the child.
class NativeWorkerLaunch
{
public:
	NativeWorkerLaunch(const char* Executable, MapWorker Worker, const std::string& Map, const char* Overlay,
		xr_span<const char* const> ProbeOptions = {})
		: Index(std::to_string(Worker.Map)), Incarnation(std::to_string(Worker.Incarnation)),
		Server("server(" + Map + "/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)"),
		Arguments{Executable, "-coop_worker_ipc", Index.c_str(), Incarnation.c_str(), "-nosound", "-overlaypath", Overlay}
	{
		Arguments.insert(Arguments.end(), ProbeOptions.begin(), ProbeOptions.end());
		Arguments.insert(Arguments.end(), {"-start", Server.c_str(), nullptr});
	}

	NativeWorkerLaunch(const NativeWorkerLaunch&) = delete;
	NativeWorkerLaunch& operator=(const NativeWorkerLaunch&) = delete;

	[[nodiscard]] const char* const* Get() const noexcept { return Arguments.data(); }

private:
	std::string Index;
	std::string Incarnation;
	std::string Server;
	std::vector<const char*> Arguments;
};
}
