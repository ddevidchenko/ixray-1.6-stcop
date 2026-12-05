#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "Hit.h"
#include "ai_space.h"
#include "level_graph.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../Include/xrRender/Kinematics.h"

bool xrServer::RegisterWorkerActor(CSE_ALifeCreatureActor& Record)
{
	if (!StandaloneMapWorker || Record.ID != u16(-1) || Record.ID_Parent != u16(-1) || Record.owner ||
		Record.s_flags.is(M_SPAWN_OBJECT_PHANTOM) || Record.RespawnTime || !game->OnPreCreate(&Record))
	{
		return false;
	}

	Record.ID = PerformIDgen(Record.ID);
	Record.s_RP = 0xfe; // Use the supplied position.
	Record.s_flags.set(M_SPAWN_OBJECT_ASPLAYER, true);
	RegisterServerEntity(&Record);
	game->OnCreate(Record.ID);
	game->OnPostCreate(Record.ID);
	return true;
}

bool xrServer::RemoveWorkerActor(Multiplayer::WorkerCombatant Actor)
{
	auto* Record = ID_to_entity(Actor.Id);
	if (!StandaloneMapWorker || !smart_cast<CSE_ALifeCreatureActor*>(Record) ||
		WorkerCombatantAt(Actor.Id, u64(-1)) != Actor)
	{
		return false;
	}
	Perform_destroy(Record, net_flags(true, true));
	return true;
}

bool xrServer::SeedWorkerActorProbe()
{
	const auto* Grid = ai().get_level_graph();
	if (!Grid || !Grid->valid_vertex_id(0))
	{
		return false;
	}

	const auto Start = Grid->vertex_position(u32(0));
	u32 Second = 1;
	while (Grid->valid_vertex_id(Second) && Start.distance_to_sqr(Grid->vertex_position(Second)) < 9.f)
	{
		++Second;
	}
	if (!Grid->valid_vertex_id(Second) || !pSettings->line_exist("mp_actor", "class"))
	{
		Msg("! Native worker actor probe needs mp_actor and walk nodes at least three metres apart");
		return false;
	}

	const Fvector Positions[]{Start, Grid->vertex_position(Second)};
	for (u32 Side = 0; Side < 2; ++Side)
	{
		auto* Record = entity_Create("mp_actor");
		auto* Actor = smart_cast<CSE_ALifeCreatureActor*>(Record);
		if (!Actor)
		{
			if (Record)
			{
				F_entity_Destroy(Record);
			}
			return false;
		}
		Actor->m_gameType.m_GameType.assign(eGameIDDeathmatch);
		Actor->o_Position = Positions[Side];
		Actor->o_Position.y += .25f;
		Actor->set_health(1.f);
		Actor->set_name_replace(Side == 0 ? "WorkerSurvivorOne" : "WorkerSurvivorTwo");
		if (!RegisterWorkerActor(*Actor))
		{
			F_entity_Destroy(Record);
			return false;
		}
		WorkerActorProbe.Bodies[Side] = Actor->ID;
	}
	WorkerActorProbe.Phase = ActorProbePhase::Registered;
	return true;
}

bool xrServer::TickWorkerActorProbe()
{
	using enum ActorProbePhase;
	auto& Probe = WorkerActorProbe;
	if (Probe.Phase == Complete)
	{
		return true;
	}

	++Probe.Tick;
	const auto Trace = [&](const char* Phase) {
		Msg("COOP-003 worker actors: map=%s phase=%s tick=%u clients=%u",
			PreparedMapDescription.map_name, Phase, Probe.Tick, GetClientsCount());
		xrLogger::FlushLog();
	};

	CActor* Actors[2]{};
	CSE_Abstract* Records[2]{};
	for (u32 Side = 0; Side < 2; ++Side)
	{
		auto* Object = Level().Objects.net_Find(Probe.Bodies[Side]);
		Actors[Side] = Object ? Object->cast_actor() : nullptr;
		Records[Side] = ID_to_entity(Probe.Bodies[Side]);
		if ((Object && (!Actors[Side] || !Object->Local() || Object->getDestroy() ||
			Object == Level().CurrentControlEntity() || Object == Level().CurrentViewEntity())) ||
			(Records[Side] && Records[Side]->owner))
		{
			return false;
		}
	}
	if (g_actor || g_actor_single || Level().game)
	{
		return false;
	}

	if (Probe.Phase == Registered)
	{
		if (!Records[0] || !Records[1] || Probe.Bodies[0] == Probe.Bodies[1])
		{
			return false;
		}
		Trace("registered");
		Probe.Phase = Spawned;
		return true;
	}
	if (Probe.Phase == Spawned && !Actors[0] && !Actors[1] && Records[0] && Records[1])
	{
		Trace("missing");
		Probe.Phase = Complete;
		return true;
	}
	if (Probe.Phase == Continued)
	{
		if (Actors[0] || Actors[1] || Records[0] || Records[1])
		{
			return false;
		}
		Trace("cleared");
		Probe.Phase = Complete;
		return true;
	}
	if (Probe.Phase == Removed || Probe.Phase == Surviving)
	{
		if (Actors[0] || Records[0] || !Actors[1] || !Actors[1]->g_Alive() || !Records[1] ||
			RemoveWorkerActor(Probe.Lives[0]))
		{
			return false;
		}
		if (Probe.Phase == Removed)
		{
			Trace("removed");
			Probe.Phase = Surviving;
			return true;
		}
		if (Actors[1]->GetfHealth() >= Probe.Health[1] - .015f)
		{
			return true;
		}
		Trace("continued");
		Probe.Phase = Continued;
		return RemoveWorkerActor(Probe.Lives[1]);
	}
	if (!Actors[0] || !Actors[1] || !Actors[0]->g_Alive() || !Actors[1]->g_Alive() || !Records[0] || !Records[1])
	{
		return false;
	}

	const auto QueueHit = [&](u32 Target) {
		for (u32 Side = 0; Side < 2; ++Side)
		{
			Probe.Health[Side] = Actors[Side]->GetfHealth();
		}
		SHit Hit(.4f, Fvector().set(1.f, 0.f, 0.f), Actors[1 - Target], BI_NONE,
			Fvector().set(0.f, 0.f, 0.f), 0.f, ALife::eHitTypeStrike, 0.f, false);
		Hit.GenHeader(GE_HIT, Probe.Bodies[Target]);
		Hit.weaponID = u16(-1);
		NET_Packet Packet;
		Hit.Write_Packet(Packet);
		Level().Send(Packet, net_flags(true, true));
	};
	const auto CheckHit = [&](u32 Target) {
		const float Health = Actors[Target]->GetfHealth();
		const auto* Record = Records[Target]->cast_creature_abstract();
		return Record && fsimilar(Record->get_health(), Health) && Health < Probe.Health[Target] - .01f &&
			fsimilar(Actors[1 - Target]->GetfHealth(), Probe.Health[1 - Target], .01f);
	};

	switch (Probe.Phase)
	{
	case Spawned:
		for (u32 Side = 0; Side < 2; ++Side)
		{
			const auto Life = WorkerCombatantAt(Probe.Bodies[Side], u64(-1));
			if (!Life)
			{
				return false;
			}
			Probe.Lives[Side] = *Life;
		}
		Trace("spawned");
		Probe.Phase = Ticked;
		return true;
	case Ticked:
		if (Actors[0]->conditions().fdelta_time() <= 0.f || Actors[1]->conditions().fdelta_time() <= 0.f)
		{
			return true;
		}
		Trace("ticked");
		QueueHit(0);
		Probe.Phase = FirstHit;
		return true;
	case FirstHit:
		if (!CheckHit(0))
		{
			return false;
		}
		Trace("firsthit");
		QueueHit(1);
		Probe.Phase = SecondHit;
		return true;
	case SecondHit:
		if (!CheckHit(1) || !RemoveWorkerActor(Probe.Lives[0]))
		{
			return false;
		}
		Trace("secondhit");
		// The next tick must remove the first actor and advance the other actor's condition.
		Probe.Health[1] = Actors[1]->GetfHealth();
		Actors[1]->conditions().ChangeHealth(-.05f);
		Probe.Phase = Removed;
		return true;
	default:
		return false;
	}
}
