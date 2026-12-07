#include "StdAfx.h"
#include "xrServer.h"
#include "AnomalyZone.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "xrServer_Objects_ALife_Monsters.h"

#include <algorithm>

bool xrServer::SeedWorkerAnomalyDamageProbe()
{
	const CSE_Abstract* Zone = nullptr;
	const CSE_Abstract* Target = nullptr;
	for (const auto& [Id, Record] : entities)
	{
		if (Record->s_flags.test(M_SPAWN_OBJECT_PHANTOM | M_SPAWN_OBJECT_ASPLAYER))
		{
			continue;
		}
		if (const auto* Anomaly = smart_cast<const CSE_ALifeAnomalyZone*>(Record))
		{
			if (Zone || xr_string_view(Record->name()) != "zone_mine_thermal_weak" ||
				Anomaly->m_owner_id != u32(-1) || (Anomaly->m_enabled_time != 0 && Anomaly->m_disabled_time != 0))
			{
				Msg("! Anomaly damage probe requires one unowned weak thermal anomaly without an on/off schedule");
				return false;
			}
			Zone = Record;
		}
		else if (const auto* Creature = Record->cast_creature_abstract(); Creature && Creature->g_Alive())
		{
			if (Target || !smart_cast<const CSE_ALifeHumanStalker*>(Record))
			{
				Msg("! Anomaly damage probe requires one authored live stalker");
				return false;
			}
			Target = Record;
		}
	}
	const auto ZoneLife = Zone ? WorkerCombatantAt(Zone->ID, u64(-1)) : std::nullopt;
	const auto TargetLife = Target ? WorkerCombatantAt(Target->ID, u64(-1)) : std::nullopt;
	if (!ZoneLife || !TargetLife)
	{
		Msg("! Anomaly damage probe is missing a registered thermal anomaly or stalker");
		return false;
	}
	AnomalyDamageProbe.emplace(*ZoneLife, *TargetLife);
	return true;
}

bool xrServer::PublishWorkerAnomalyDamageProbe(u64 Tick)
{
	using Mark = Multiplayer::WorkerAnomalyDamageProbe::Mark;
	if (!AnomalyDamageProbe || AnomalyDamageProbe->IsComplete())
	{
		return true;
	}
	const auto* Authority = WorkerTickAuthority();
	const auto ZoneLife = AnomalyDamageProbe->ZoneLife();
	const auto TargetLife = AnomalyDamageProbe->TargetLife();
	auto* ZoneObject = Level().Objects.net_Find(ZoneLife.Id);
	const auto* Zone = ZoneObject ? smart_cast<CAnomalyZone*>(ZoneObject) : nullptr;
	auto* TargetObject = Level().Objects.net_Find(TargetLife.Id);
	const auto* Target = TargetObject ? TargetObject->cast_stalker() : nullptr;
	if (!Authority || !Zone || !Zone->Local() || Zone->getDestroy() || !Target || !Target->Local() || Target->getDestroy() ||
		WorkerCombatantAt(ZoneLife.Id, u64(-1)) != ZoneLife || WorkerCombatantAt(TargetLife.Id, u64(-1)) != TargetLife)
	{
		Msg("! Anomaly damage probe lost an authored participant");
		return false;
	}
	const auto Evidence = AnomalyDamageProbe->Publish(*Authority, Tick);
	if (!Target->g_Alive() && std::ranges::find(Evidence, Mark::Damage) == Evidence.end())
	{
		Msg("! Anomaly damage probe lost its stalker before the observed thermal blowout");
		return false;
	}
	for (const auto Event : Evidence)
	{
		if (Encounter && Event != Mark::WrongStep)
		{
			using EncounterMark = Multiplayer::WorkerEncounter::Mark;
			if (Event == Mark::Damage && !ReportWorkerEncounter(Tick, EncounterMark::Anomaly))
			{
				return false;
			}
			if (Event == Mark::Missing && !ReportWorkerEncounter(Tick, EncounterMark::Missing))
			{
				return false;
			}
			continue;
		}
		const char* Phase = "";
		switch (Event)
		{
		case Mark::Advanced: Phase = "advanced"; break;
		case Mark::Blowout: Phase = "blowout"; break;
		case Mark::Damage: Phase = "damage"; break;
		case Mark::Missing: Phase = "missing"; break;
		case Mark::WrongStep:
			Msg("! Anomaly damage probe did not advance one fixed step at tick %llu", static_cast<unsigned long long>(Tick));
			return false;
		}
		Msg("COOP-004 worker anomaly damage: map=%s phase=%s tick=%llu clients=%u",
			PreparedMapDescription.map_name, Phase, static_cast<unsigned long long>(Tick), GetClientsCount());
		xrLogger::FlushLog();
	}
	return true;
}
