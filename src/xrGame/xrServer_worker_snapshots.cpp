#include "StdAfx.h"
#include "xrServer.h"

std::optional<Multiplayer::SurvivorSnapshotBytes> xrServer::CaptureWorkerSurvivor(Multiplayer::WorkerCombatant)
{
	return {};
}

bool xrServer::RestoreWorkerSurvivor(Multiplayer::WorkerCombatant, xr_span<const u8>)
{
	return false;
}
