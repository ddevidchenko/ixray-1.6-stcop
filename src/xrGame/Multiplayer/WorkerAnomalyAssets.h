#pragma once

#include "AuthoredAnomalyDefinition.h"

class CInifile;
class CPatrolPathStorage;

namespace Multiplayer
{
template <class T>
using WorkerAnomalyList = xr_vector<T>;
using WorkerAnomalyDefinition = AuthoredAnomaly::Definition<xr_string, WorkerAnomalyList>;

[[nodiscard]] std::expected<WorkerAnomalyDefinition, AuthoredAnomaly::Failure> ReadWorkerAnomalyDefinition(
	const CInifile& SpawnIni, const CInifile& ItemSettings, const CPatrolPathStorage& Patrols, xr_span<const shared_str> Fields);
}
