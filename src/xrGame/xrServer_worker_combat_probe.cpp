#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Entity.h"
#include "Hit.h"
#include "xrServer_Objects_ALife_Monsters.h"

bool xrServer::SeedWorkerCombatProbe()
{
	xr_vector<u16> Stalkers;
	for (const auto& [Id, Record] : entities)
	{
		const auto* Stalker = smart_cast<const CSE_ALifeHumanStalker*>(Record);
		if (Stalker && Stalker->g_Alive() && !Stalker->s_flags.test(M_SPAWN_OBJECT_PHANTOM | M_SPAWN_OBJECT_ASPLAYER))
		{
			Stalkers.push_back(Id);
		}
	}
	if (Stalkers.size() != 2)
	{
		Msg("! Native worker combat requires two live authored stalkers");
		return false;
	}
	std::ranges::sort(Stalkers);
	WorkerCombatProbe.Attacker = Stalkers.front();
	WorkerCombatProbe.Victim = Stalkers.back();
	WorkerCombatProbe.Phase = CombatProbePhase::Initial;
	return true;
}

bool xrServer::TickWorkerCombatProbe()
{
	using enum CombatProbePhase;
	auto& Probe = WorkerCombatProbe;
	if (Probe.Phase == Complete)
	{
		return true;
	}

	++Probe.Tick;
	const auto Trace = [&](const char* Phase) {
		Msg("COOP-003 worker combat: map=%s phase=%s tick=%u clients=%u",
			PreparedMapDescription.map_name, Phase, Probe.Tick, GetClientsCount());
	};

	auto& Objects = Level().Objects;
	auto* Attacker = Objects.net_Find(Probe.Attacker);
	auto* VictimObject = Objects.net_Find(Probe.Victim);
	auto* Victim = VictimObject ? VictimObject->cast_entity() : nullptr;
	auto* Record = smart_cast<CSE_ALifeHumanStalker*>(ID_to_entity(Probe.Victim));
	if (!Attacker || !Victim || !Record || !Attacker->Local() || !Victim->Local())
	{
		return false;
	}

	const auto ScoreMatches = [&] {
		const auto AttackerLife = WorkerCombatantAt(Probe.Attacker, u64(-1));
		const auto VictimLife = WorkerCombatantAt(Probe.Victim, u64(-1));
		return AttackerLife && VictimLife &&
			WorkerCombat.Score(*AttackerLife) == Multiplayer::WorkerCombatScore{1, 0, 0} &&
			WorkerCombat.Score(*VictimLife) == Multiplayer::WorkerCombatScore{0, 1, 0};
	};

	const auto QueueHit = [&](float Power, u16 Type) {
		SHit Shot(Power, Fvector().set(1.f, 0.f, 0.f), Attacker, 0, Fvector().set(0.f, 0.f, 0.f),
			0.f, ALife::eHitTypeFireWound, 1.f, false);
		Shot.GenHeader(Type, Probe.Victim);
		Shot.weaponID = u16(-1);
		NET_Packet Packet;
		Shot.Write_Packet(Packet);
		Level().Send(Packet, net_flags(true, true));
	};

	switch (Probe.Phase)
	{
	case Initial:
		Probe.StartingHealth = Victim->GetfHealth();
		if (!Victim->g_Alive() || !Record->g_Alive())
		{
			return false;
		}
		QueueHit(.1f, GE_HIT);
		Trace("queued");
		Probe.Phase = Hit;
		return Victim->GetfHealth() == Probe.StartingHealth;
	case Hit:
		if (Victim->GetfHealth() == Probe.StartingHealth && Record->get_health() == Probe.StartingHealth)
		{
			Trace("missing");
			Probe.Phase = Complete;
			return true;
		}
		if (!Victim->g_Alive() || Victim->GetfHealth() >= Probe.StartingHealth ||
			!fsimilar(Record->get_health(), Victim->GetfHealth()))
		{
			return false;
		}
		Trace("hit");
		QueueHit(1000.f, GE_HIT_STATISTIC);
		Probe.Phase = Death;
		return Victim->g_Alive();
	case Death:
		if (Victim->g_Alive() || Record->g_Alive() || Victim->killer_id() != Probe.Attacker ||
			Record->get_killer_id() != Probe.Attacker || !Victim->AlreadyDie() || !ScoreMatches())
		{
			return false;
		}
		Probe.DeathTime = Record->m_game_death_time;
		Trace("death");
		QueueHit(1000.f, GE_HIT_STATISTIC);
		{
			NET_Packet Duplicate;
			CGameObject::u_EventGen(Duplicate, GE_DIE, Probe.Victim);
			Duplicate.w_u16(Probe.Attacker);
			Duplicate.w_u32(0);
			Level().Send(Duplicate, net_flags(true, true));
		}
		Probe.Phase = Stable;
		return true;
	case Stable:
		if (Victim->g_Alive() || Record->g_Alive() || Victim->killer_id() != Probe.Attacker ||
			Record->get_killer_id() != Probe.Attacker || Record->m_game_death_time != Probe.DeathTime || !ScoreMatches())
		{
			return false;
		}
		Trace("stable");
		Probe.Phase = Complete;
		return true;
	default:
		return false;
	}
}

