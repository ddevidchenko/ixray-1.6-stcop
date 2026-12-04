#pragma once

#include "LocalBotMatch.h"

class xrServer;

namespace Multiplayer::LocalBotMatch
{
class Spawns
{
	xr_vector<u32> ManagedChunks;
	xr_vector<u32> SelectedChunks;
	xr_vector<xr_vector<u8>> Copies;
	u32 Target = 0;

public:
	Error Prepare(xrServer& Server, u32 Count);
	bool IncludesLevelChunk(u32 Chunk) const;
	bool SpawnCopies(xrServer& Server) const;
	u32 Count() const { return Target; }
};
} // namespace Multiplayer::LocalBotMatch

