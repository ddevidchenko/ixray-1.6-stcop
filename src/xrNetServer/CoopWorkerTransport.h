#pragma once

#include "NET_Shared.h"
#include "Multiplayer/CoopWorkerEndpoint.h"

namespace Multiplayer::Coop::Ipc
{
// The dedicated entry point reserves these inherited pipes before engine logging starts.
XRNETSERVER_API bool OpenNativeWorkerTransport(MapWorker Identity) noexcept;
XRNETSERVER_API bool NativeWorkerTransportOpen() noexcept;
XRNETSERVER_API WorkerPoll PollNativeWorkerTransport(u32 ArrivalNodes, IWorkerSurvivors* Survivors) noexcept;
}
