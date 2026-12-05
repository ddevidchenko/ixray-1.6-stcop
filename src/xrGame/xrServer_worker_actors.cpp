#include "StdAfx.h"
#include "xrServer.h"
#include "xrServer_Objects_ALife_Monsters.h"

Multiplayer::WorkerObjectRole xrServer::WorkerRole(const CSE_Abstract& Record) const
{
	return Multiplayer::ResolveWorkerObjectRole({
		.Phantom = Record.s_flags.is(M_SPAWN_OBJECT_PHANTOM),
		.Player = Record.s_flags.is(M_SPAWN_OBJECT_ASPLAYER),
		.Actor = smart_cast<const CSE_ALifeCreatureActor*>(&Record) != nullptr,
		.WorkerOwned = WorkerActorIds.contains(Record.ID)});
}

bool xrServer::RegisterWorkerActor(CSE_ALifeCreatureActor& Record)
{
	return Record.m_holderID == u16(-1) && RegisterWorkerRecord(Record, true);
}

bool xrServer::RegisterWorkerRecord(CSE_Abstract& Record, bool Survivor)
{
	if (!StandaloneMapWorker || Record.ID != u16(-1) || Record.ID_Parent != u16(-1) || Record.owner ||
		!Record.children.empty() || Record.s_flags.is(M_SPAWN_OBJECT_PHANTOM) || Record.RespawnTime ||
		!Record.m_gameType.MatchType(static_cast<u16>(game->Type())) || !game->OnPreCreate(&Record))
	{
		return false;
	}

	Record.ID = PerformIDgen(Record.ID);
	Record.s_RP = 0xfe; // Use the supplied position.
	Record.s_flags.set(M_SPAWN_OBJECT_ASPLAYER, Survivor);
	if (Survivor)
	{
		WorkerActorIds.insert(Record.ID);
	}
	RegisterServerEntity(&Record);
	game->OnCreate(Record.ID);
	game->OnPostCreate(Record.ID);
	return true;
}

bool xrServer::RemoveWorkerActor(Multiplayer::WorkerCombatant Actor)
{
	auto* Record = ID_to_entity(Actor.Id);
	if (!StandaloneMapWorker || !Record || WorkerRole(*Record) != Multiplayer::WorkerObjectRole::Survivor ||
		WorkerCombatantAt(Actor.Id, u64(-1)) != Actor)
	{
		return false;
	}
	Perform_destroy(Record, net_flags(true, true));
	return true;
}
