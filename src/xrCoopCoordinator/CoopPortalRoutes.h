#pragma once

#include "CoopWorkerMapGameplay.h"

#include <string>
#include <vector>

namespace Multiplayer::Coop
{
class LanAdmissions;

// The host maps an authored source name to a live destination and a one-based arrival node.
class PortalRoutes
{
public:
	[[nodiscard]] bool Add(xr_string_view Specification, xr_span<const std::string> Maps);
	[[nodiscard]] bool Empty() const noexcept { return Routes.empty(); }
	[[nodiscard]] std::size_t Dispatch(const Ipc::MapGameplayReply&, xr_span<const MapWorker> Available, LanAdmissions&) const noexcept;

private:
	struct Route
	{
		u32 Source;
		PortalName Portal;
		u32 Destination;
		u32 Arrival;
	};

	std::vector<Route> Routes;
};
}
