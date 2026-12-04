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
	BotSettings Settings;

public:
	Error Prepare(xrServer& Server, BotSettings Bots);
	bool IncludesLevelChunk(u32 Chunk) const;
	bool SpawnCopies(xrServer& Server) const;
	BotSettings Bots() const { return Settings; }
};
} // namespace Multiplayer::LocalBotMatch

