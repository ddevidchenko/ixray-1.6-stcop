#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Entity.h"
#include "Hit.h"
#include "WeaponMagazined.h"
#include "ai/stalker/ai_stalker.h"
#include "inventory.h"
#include "xrServer_Objects_ALife_Monsters.h"

bool xrServer::SeedWorkerCombatProbe(bool Autonomous)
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
	if (Autonomous)
	{
		WorkerStalkerProbe.Stalkers[0].Body = Stalkers.front();
		WorkerStalkerProbe.Stalkers[1].Body = Stalkers.back();
		WorkerStalkerProbe.Phase = StalkerProbePhase::WaitingForWeapons;
	}
	else
	{
		WorkerCombatProbe.Attacker = Stalkers.front();
		WorkerCombatProbe.Victim = Stalkers.back();
		WorkerCombatProbe.Phase = CombatProbePhase::Initial;
	}
	return true;
}

void xrServer::TraceWorkerStalkerProbe(const char* Phase)
{
	Msg("COOP-003 worker stalkers: map=%s phase=%s tick=%u clients=%u",
		PreparedMapDescription.map_name, Phase, WorkerStalkerProbe.Tick, GetClientsCount());
	xrLogger::FlushLog();
}

void xrServer::ObserveWorkerStalkerHit(const CObject* Source, const CObject& Victim, CObject& Weapon)
{
	const auto Phase = WorkerStalkerProbe.Phase;
	if ((Phase != StalkerProbePhase::Armed && Phase != StalkerProbePhase::Hit) || !Source ||
		Weapon.H_Parent() != Source || !Weapon.Local())
	{
		return;
	}

	auto* Object = Weapon.cast_game_object();
	if (!Object || !Object->cast_weapon_magazined())
	{
		return;
	}
	auto& Stalkers = WorkerStalkerProbe.Stalkers;
	for (u32 Side = 0; Side < 2; ++Side)
	{
		if (Victim.ID() == Stalkers[Side].Body && Source->ID() == Stalkers[1 - Side].Body)
		{
			Stalkers[Side].HitByOpponent = true;
			return;
		}
	}
}

bool xrServer::TickWorkerStalkerProbe()
{
	using enum StalkerProbePhase;
	auto& Probe = WorkerStalkerProbe;
	if (Probe.Phase == Complete)
	{
		return true;
	}

	++Probe.Tick;
	CAI_Stalker* Stalkers[2]{};
	for (u32 Side = 0; Side < 2; ++Side)
	{
		auto* Object = Level().Objects.net_Find(Probe.Stalkers[Side].Body);
		Stalkers[Side] = Object ? Object->cast_stalker() : nullptr;
		if (!Stalkers[Side] || !Object->Local() || Object->getDestroy())
		{
			return false;
		}
	}

	if (Probe.Phase == WaitingForWeapons || Probe.Phase == Armed)
	{
		const auto FindFirearm = [](CAI_Stalker& Stalker) -> CWeaponMagazined* {
			const auto Firearm = [&](CInventoryItem* Item) -> CWeaponMagazined* {
				auto* Weapon = Item ? Item->cast_weapon_magazined() : nullptr;
				return Weapon && Weapon->Local() && !Weapon->getDestroy() && Weapon->H_Parent() == &Stalker ? Weapon : nullptr;
			};
			if (auto* Active = Firearm(Stalker.inventory().ActiveItem()))
			{
				return Active;
			}
			for (auto* Item : Stalker.inventory().m_all)
			{
				if (auto* Weapon = Firearm(Item))
				{
					return Weapon;
				}
			}
			return nullptr;
		};
		CWeaponMagazined* Weapons[]{FindFirearm(*Stalkers[0]), FindFirearm(*Stalkers[1])};
		if (Probe.Phase == WaitingForWeapons)
		{
			if (!Stalkers[0]->g_Alive() || !Stalkers[1]->g_Alive() ||
				!Stalkers[0]->is_relation_enemy(Stalkers[1]) || !Stalkers[1]->is_relation_enemy(Stalkers[0]))
			{
				Msg("! Native worker stalker combat requires two live mutually hostile stalkers");
				return false;
			}
			if (Weapons[0] && Weapons[1])
			{
				TraceWorkerStalkerProbe("armed");
				Probe.Phase = Armed;
			}
			return true;
		}

		if (Probe.Stalkers[0].HitByOpponent || Probe.Stalkers[1].HitByOpponent)
		{
			TraceWorkerStalkerProbe("hit");
			Probe.Phase = Hit;
			return true;
		}

		for (u32 Side = 0; Side < 2; ++Side)
		{
			auto& Observation = Probe.Stalkers[Side];
			const auto* Weapon = Weapons[Side];
			if (!Weapon || Weapon->GetNextState() == Weapon->GetState())
			{
				Observation.PendingWeapon = u16(-1);
				continue;
			}
			if (Observation.PendingWeapon != Weapon->ID() || Observation.PendingState != Weapon->GetNextState())
			{
				Observation.PendingWeapon = Weapon->ID();
				Observation.PendingState = Weapon->GetNextState();
				Observation.PendingSince = Device.dwTimeGlobal;
			}
			else if (Device.dwTimeGlobal - Observation.PendingSince >= 2000)
			{
				TraceWorkerStalkerProbe("missing");
				Probe.Phase = Complete;
				return true;
			}
		}
		return true;
	}

	for (u32 Side = 0; Side < 2; ++Side)
	{
		if (Stalkers[Side]->g_Alive())
		{
			continue;
		}
		const auto& Victim = Probe.Stalkers[Side];
		const u16 Killer = Probe.Stalkers[1 - Side].Body;
		auto* Record = ID_to_entity(Victim.Body);
		const auto* Creature = Record ? Record->cast_creature_abstract() : nullptr;
		const auto VictimLife = WorkerCombatantAt(Victim.Body, u64(-1));
		const auto KillerLife = WorkerCombatantAt(Killer, u64(-1));
		if (!Victim.HitByOpponent || !Creature || Creature->g_Alive() ||
			Creature->get_killer_id() != Killer || Stalkers[Side]->killer_id() != Killer ||
			!Stalkers[Side]->AlreadyDie() || !VictimLife || !KillerLife)
		{
			return false;
		}
		const auto VictimScore = WorkerCombat.Score(*VictimLife);
		const auto KillerScore = WorkerCombat.Score(*KillerLife);
		if (!VictimScore || VictimScore->Deaths != 1 || VictimScore->SelfDeaths != 0 ||
			!KillerScore || KillerScore->Kills != 1 || KillerScore->SelfDeaths != 0)
		{
			return false;
		}
		TraceWorkerStalkerProbe("death");
		Probe.Phase = Complete;
		return true;
	}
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

