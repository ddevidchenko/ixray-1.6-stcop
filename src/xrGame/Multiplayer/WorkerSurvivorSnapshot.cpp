#include "WorkerSurvivorSnapshot.h"

namespace Multiplayer
{
std::optional<SurvivorSnapshotBytes> EncodeSurvivorSnapshot(const SurvivorSnapshot&)
{
	return {};
}

std::optional<SurvivorSnapshot> DecodeSurvivorSnapshot(xr_span<const u8>)
{
	return {};
}
}
