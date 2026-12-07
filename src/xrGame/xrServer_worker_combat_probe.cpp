#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Entity.h"
#include "Hit.h"
#include "WeaponMagazined.h"
#include "ai/stalker/ai_stalker.h"
#include "inventory.h"
#include "xrServer_Objects_ALife_Monsters.h"

namespace
{
CAI_Stalker* FindStalkerProbeBody(u16 Body)
{
	auto* Object = Level().Objects.net_Find(Body);
	return Object && Object->Local() && !Object->getDestroy() ? Object->cast_stalker() : nullptr;
}

CWeaponMagazined* FindStalkerProbeFirearm(CAI_Stalker& Stalker)
{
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
}
}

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
		const auto First = WorkerCombatantAt(Stalkers.front(), u64(-1));
		const auto Second = WorkerCombatantAt(Stalkers.back(), u64(-1));
		if (!First || !Second)
		{
			Msg("! Native worker combat requires two registered stalker lives");
			return false;
		}
		WorkerStalkerProbe.emplace(Multiplayer::WorkerStalkerCombatProbe::Pair{*First, *Second});
	}
	else
	{
		WorkerCombatProbe.Attacker = Stalkers.front();
		WorkerCombatProbe.Victim = Stalkers.back();
		WorkerCombatProbe.Phase = CombatProbePhase::Initial;
	}
	return true;
}

void xrServer::ObserveWorkerStalkerWeapons()
{
	if (!WorkerStalkerProbe || !WorkerStalkerProbe->WaitingForWeapons())
	{
		return;
	}
	const auto& [First, Second] = WorkerStalkerProbe->Participants();
	auto* FirstStalker = FindStalkerProbeBody(First.Id);
	auto* SecondStalker = FindStalkerProbeBody(Second.Id);
	if (FirstStalker && SecondStalker && FirstStalker->g_Alive() && SecondStalker->g_Alive() &&
		FirstStalker->is_relation_enemy(SecondStalker) && SecondStalker->is_relation_enemy(FirstStalker) &&
		FindStalkerProbeFirearm(*FirstStalker) && FindStalkerProbeFirearm(*SecondStalker))
	{
		if (const auto* Authority = WorkerTickAuthority())
		{
			WorkerStalkerProbe->ObserveArmed(*Authority);
		}
	}
}

void xrServer::ObserveWorkerStalkerHit(Multiplayer::WorkerCombatant Attacker, Multiplayer::WorkerCombatant Victim,
	const CObject& Source, CObject& Weapon)
{
	if (Weapon.H_Parent() != &Source || !Weapon.Local())
	{
		return;
	}
	auto* Object = Weapon.cast_game_object();
	if (!Object || !Object->cast_weapon_magazined())
	{
		return;
	}
	if (const auto* Authority = WorkerTickAuthority())
	{
		WorkerStalkerProbe->ObserveHit(*Authority, Attacker, Victim);
	}
}

bool xrServer::PublishWorkerStalkerProbe(u64 Tick)
{
	using Probe = Multiplayer::WorkerStalkerCombatProbe;
	if (!WorkerStalkerProbe || WorkerStalkerProbe->IsComplete())
	{
		return true;
	}

	const auto& Lives = WorkerStalkerProbe->Participants();
	const xr_array<CAI_Stalker*, 2> Stalkers{FindStalkerProbeBody(Lives[0].Id), FindStalkerProbeBody(Lives[1].Id)};
	if (!Stalkers[0] || !Stalkers[1])
	{
		Msg("! Native worker stalker combat lost an authored stalker body");
		return false;
	}
	if (WorkerStalkerProbe->WaitingForWeapons() && Stalkers[0]->g_Alive() && Stalkers[1]->g_Alive() &&
		(!Stalkers[0]->is_relation_enemy(Stalkers[1]) || !Stalkers[1]->is_relation_enemy(Stalkers[0])))
	{
		Msg("! Native worker stalker combat requires two mutually hostile stalkers");
		return false;
	}
	Probe::Bodies Bodies{};
	for (std::size_t Side = 0; Side < Lives.size(); ++Side)
	{
		const auto& Life = Lives[Side];
		const auto Current = WorkerCombatantAt(Life.Id, u64(-1));
		if (!Current)
		{
			Msg("! Native worker stalker combat lost an authored stalker life");
			return false;
		}
		auto& Body = Bodies[Side];
		Body.Life = *Current;
		auto* Stalker = Stalkers[Side];
		if (Stalker->g_Alive())
		{
			if (const auto* Weapon = FindStalkerProbeFirearm(*Stalker); Weapon && Weapon->GetNextState() != Weapon->GetState())
			{
				if (const auto WeaponLife = WorkerCombatantAt(Weapon->ID(), u64(-1)))
				{
					Body.Pending = Probe::WeaponTransition{*WeaponLife, Weapon->GetNextState()};
				}
			}
			continue;
		}
		const auto& Killer = Lives[1 - Side];
		auto* Record = ID_to_entity(Life.Id);
		const auto* Creature = Record ? Record->cast_creature_abstract() : nullptr;
		const auto VictimScore = WorkerCombat.Score(Life);
		const auto KillerScore = WorkerCombat.Score(Killer);
		const bool Scored = Creature && !Creature->g_Alive() && Creature->get_killer_id() == Killer.Id &&
			Stalker->killer_id() == Killer.Id && Stalker->AlreadyDie() && VictimScore && VictimScore->Deaths == 1 &&
			VictimScore->SelfDeaths == 0 && KillerScore && KillerScore->Kills == 1 && KillerScore->SelfDeaths == 0;
		Body.Death = Scored ? Probe::Body::DeathState::Scored : Probe::Body::DeathState::Invalid;
	}
	const auto* Authority = WorkerTickAuthority();
	const auto Evidence = Authority ? WorkerStalkerProbe->Publish(*Authority, Tick, Bodies) : std::nullopt;
	if (!Evidence)
	{
		Msg("! Native worker stalker combat lost a participant or lacked committed firearm damage and score evidence");
		return false;
	}
	for (const auto Mark : *Evidence)
	{
		if (Encounter)
		{
			using EncounterMark = Multiplayer::WorkerEncounter::Mark;
			if (Mark == Probe::Mark::Death && !ReportWorkerEncounter(Tick, EncounterMark::Stalker))
			{
				return false;
			}
			if (Mark == Probe::Mark::Missing && !ReportWorkerEncounter(Tick, EncounterMark::Missing))
			{
				return false;
			}
			continue;
		}
		const char* Phase = "";
		switch (Mark)
		{
		case Probe::Mark::Armed: Phase = "armed"; break;
		case Probe::Mark::Hit: Phase = "hit"; break;
		case Probe::Mark::Death: Phase = "death"; break;
		case Probe::Mark::Missing: Phase = "missing"; break;
		}
		Msg("COOP-003 worker stalkers: map=%s phase=%s tick=%llu clients=%u",
			PreparedMapDescription.map_name, Phase, static_cast<unsigned long long>(Tick), GetClientsCount());
		xrLogger::FlushLog();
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

