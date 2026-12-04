#include "StdAfx.h"
#include "LocalBotSpawns.h"
#include "LocalBotPlacement.h"
#include "LocalBotProfile.h"
#include "ArenaLadderNavigation.h"
#include "../ai_space.h"
#include "../game_sv_base.h"
#include "../level_graph.h"
#include "../xrServer.h"
#include "../../xrServerEntities/xrMessages.h"
#include "../../xrServerEntities/clsid_game.h"
#include "../../xrServerEntities/xrServer_Objects_ALife_Monsters.h"

#include <cstring>

namespace Multiplayer::LocalBotMatch
{
namespace
{
constexpr u32 SpawnSearchBudget = 8192;
constexpr f32 PlayerStartHeightTolerance = .65f;

Point ToPoint(const Fvector& Position)
{
	return {Position.x, Position.y, Position.z};
}

struct StalkerSource
{
	u32 Chunk;
	xr_unique_ptr<CSE_ALifeHumanStalker> Entity;
};

xr_unique_ptr<CSE_ALifeHumanStalker> CreateReusableStalker(xrServer& Server)
{
	if (!pSettings->section_exist(ReusableStalkerSection) || !pSettings->line_exist(ReusableStalkerSection, "class") ||
		pSettings->r_clsid(ReusableStalkerSection, "class") != CLSID_AI_STALKER)
	{
		return {};
	}
	auto* Entity = Server.entity_Create(ReusableStalkerSection);
	auto* Stalker = smart_cast<CSE_ALifeHumanStalker*>(Entity);
	if (!Stalker)
	{
		F_entity_Destroy(Entity);
		return {};
	}
	xr_unique_ptr<CSE_ALifeHumanStalker> Result(Stalker);
	if (!Stalker->m_ini_string.size() || !Stalker->match_configuration())
	{
		return {};
	}
	const auto& Loadout = Stalker->spawn_ini();
	const char* Item;
	const char* Value;
	if (!Loadout.section_exist("spawn") || !Loadout.r_line("spawn", 0, &Item, &Value))
	{
		return {};
	}
	int Index = 0;
	do
	{
		if (!pSettings->section_exist(Item) || !pSettings->line_exist(Item, "class"))
		{
			return {};
		}
	} while (Loadout.r_line("spawn", ++Index, &Item, &Value));
	Stalker->m_gameType.m_GameType.assign(eGameIDDeathmatch);
	Stalker->specific_character();
	return Result;
}
} // namespace

Error Spawns::Prepare(xrServer& Server, BotSettings Bots)
{
	const auto* Navigation = ai().ArenaLadderLinks();
	if (!Navigation || Server.game->custom_sls_default())
	{
		return Error::NoSpawnSpace;
	}

	const auto LevelSpawn = FS.rg_open("$level$", "level.spawn");
	const auto& Grid = ai().level_graph();
	const auto Standing = [&](u32 Node) -> std::optional<WalkNode>
	{
		if (!Navigation->AllowsStandingSpawn(Node))
		{
			return {};
		}
		const auto* Vertex = Grid.vertex(Node);
		return WalkNode{ToPoint(Grid.vertex_position(Node)), {Vertex->link(0), Vertex->link(1), Vertex->link(2), Vertex->link(3)}};
	};

	xr_vector<StalkerSource> Stalkers;
	xr_vector<Anchor> Anchors;
	u32 ChunkId = 0;
	auto* Chunk = LevelSpawn ? LevelSpawn->open_chunk_iterator(ChunkId) : nullptr;
	const xr_scope_exit CloseChunk([&]
	{
		if (Chunk)
		{
			Chunk->close();
		}
	});
	for (; Chunk; Chunk = LevelSpawn->open_chunk_iterator(ChunkId, Chunk))
	{
		NET_Packet Packet;
		const auto Size = Chunk->length();
		if (Size <= sizeof(u16) || Size > sizeof(Packet.B.data))
		{
			return Error::RosterMismatch;
		}
		Packet.B.count = Size;
		Chunk->r(Packet.B.data, Size);
		u16 Type = 0;
		Packet.r_begin(Type);
		const char* Section = reinterpret_cast<const char*>(Packet.B.data + sizeof(Type));
		const char* End = static_cast<const char*>(std::memchr(Section, 0, Size - sizeof(Type)));
		if (Type != M_SPAWN || !End || End == Section || End - Section >= sizeof(string64))
		{
			return Error::RosterMismatch;
		}
		if (!pSettings->section_exist(Section) || !pSettings->line_exist(Section, "class") || pSettings->r_clsid(Section, "class") != CLSID_AI_STALKER)
		{
			continue;
		}
		auto* Entity = Server.entity_Create(Section);
		auto* Stalker = smart_cast<CSE_ALifeHumanStalker*>(Entity);
		if (!Stalker)
		{
			F_entity_Destroy(Entity);
			return Error::RosterMismatch;
		}
		xr_unique_ptr<CSE_ALifeHumanStalker> Owner(Stalker);
		if (!Stalker->Spawn_Read(Packet))
		{
			return Error::RosterMismatch;
		}
		if (!Stalker->g_Alive() || !Stalker->m_gameType.MatchType(u16(Server.game->Type())) || !Stalker->match_configuration())
		{
			continue;
		}
		ManagedChunks.push_back(ChunkId);
		if (Stalker->ID_Parent != u16(-1) || Stalker->s_flags.is(M_SPAWN_OBJECT_ASPLAYER) ||
			Stalker->s_flags.is(M_SPAWN_OBJECT_PHANTOM) || !_valid(Stalker->o_Position))
		{
			continue;
		}
		const u32 Node = Navigation->ProjectWalkVertex(Stalker->o_Position);
		if (!Navigation->AllowsStandingSpawn(Node))
		{
			continue;
		}
		Anchors.push_back({Node, ToPoint(Stalker->o_Position)});
		Stalkers.push_back({ChunkId, std::move(Owner)});
	}
	if (Anchors.empty() && !ManagedChunks.empty())
	{
		return Error::NoStalker;
	}

	xr_vector<Point> Reserved;
	xr_vector<u32> FallbackNodes;
	for (const auto& Respawn : Server.game->rpoints[0])
	{
		Reserved.push_back(ToPoint(Respawn.P));
		if (Anchors.empty())
		{
			const u32 Node = Navigation->ProjectWalkVertex(Respawn.P, PlayerStartHeightTolerance);
			if (Navigation->AllowsStandingSpawn(Node))
			{
				FallbackNodes.push_back(Node);
			}
		}
	}
	Separation Clearance{1.5f, 1.8f};
	if (const auto Baked = Navigation->BakedStandingClearance())
	{
		Clearance.Horizontal = std::max(Clearance.Horizontal, 2.f * Baked->HalfWidth);
		Clearance.Vertical = std::max(Clearance.Vertical, Baked->Height);
	}
	const auto Slots = PlanSpawns(Bots.Count, Anchors, Reserved, Clearance, SpawnSearchBudget, Standing, FallbackNodes);
	if (!Slots)
	{
		return Error::NoSpawnSpace;
	}

	xr_unique_ptr<CSE_ALifeHumanStalker> Reusable;
	if (!Slots->front().Source)
	{
		Reusable = CreateReusableStalker(Server);
		if (!Reusable)
		{
			return Error::ProfileUnavailable;
		}
		Msg("Local bot profile: section=%s", ReusableStalkerSection);
	}

	for (const auto& Slot : *Slots)
	{
		if (Slot.Authored)
		{
			SelectedChunks.push_back(Stalkers[*Slot.Source].Chunk);
			continue;
		}
		auto& Copy = Slot.Source ? *Stalkers[*Slot.Source].Entity : *Reusable;
		Copy.ID = Copy.ID_Parent = Copy.ID_Phantom = u16(-1);
		Copy.m_tSpawnID = u16(-1);
		Copy.m_tNodeID = Slot.Node;
		Copy.o_Position.set(Slot.Feet.X, Slot.Feet.Y, Slot.Feet.Z);
		string64 Name;
		xr_sprintf(Name, "local_bot_%u", u32(Copies.size() + 1));
		Copy.set_name_replace(Name);
		NET_Packet Packet;
		Copy.Spawn_Write(Packet, true);
		Copies.emplace_back(Packet.B.data, Packet.B.data + Packet.B.count);
	}
	std::sort(ManagedChunks.begin(), ManagedChunks.end());
	Settings = Bots;
	return Error::None;
}

bool Spawns::IncludesLevelChunk(u32 Chunk) const
{
	return !std::binary_search(ManagedChunks.begin(), ManagedChunks.end(), Chunk) ||
		   std::find(SelectedChunks.begin(), SelectedChunks.end(), Chunk) != SelectedChunks.end();
}

bool Spawns::SpawnCopies(xrServer& Server) const
{
	ClientID Sender;
	Sender.set(0);
	for (const auto& Bytes : Copies)
	{
		NET_Packet Packet;
		Packet.construct(Bytes.data(), u32(Bytes.size()));
		u16 Type = 0;
		Packet.r_begin(Type);
		if (!Server.Process_spawn(Packet, Sender))
		{
			return false;
		}
	}
	return true;
}
} // namespace Multiplayer::LocalBotMatch

