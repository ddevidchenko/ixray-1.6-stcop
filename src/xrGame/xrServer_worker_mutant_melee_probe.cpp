#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/stalker/ai_stalker.h"
#include "xrServer_Objects_ALife_Monsters.h"

bool xrServer::SeedWorkerMutantMeleeProbe()
{
	const CSE_Abstract* Mutant = nullptr;
	const CSE_Abstract* Target = nullptr;
	for (const auto& [Id, Record] : entities)
	{
		const auto* Creature = Record->cast_creature_abstract();
		if (!Creature || !Creature->g_Alive() || Record->s_flags.test(M_SPAWN_OBJECT_PHANTOM | M_SPAWN_OBJECT_ASPLAYER))
		{
			continue;
		}
		if (xr_string_view(Record->name()) == "boar_normal" && !Mutant)
		{
			Mutant = Record;
		}
		else if (smart_cast<const CSE_ALifeHumanStalker*>(Record) && !Target)
		{
			Target = Record;
		}
		else
		{
			Msg("! Mutant melee fixture requires exactly one live boar_normal and one live stalker");
			return false;
		}
	}
	const auto MutantLife = Mutant ? WorkerCombatantAt(Mutant->ID, u64(-1)) : std::nullopt;
	const auto TargetLife = Target ? WorkerCombatantAt(Target->ID, u64(-1)) : std::nullopt;
	if (!MutantLife || !TargetLife)
	{
		Msg("! Mutant melee fixture is missing a registered boar or stalker");
		return false;
	}
	const auto& Start = Mutant->o_Position;
	const auto& Destination = Target->o_Position;
	const float X = Start.x - Destination.x;
	const float Z = Start.z - Destination.z;
	if (X * X + Z * Z < 9.f)
	{
		Msg("! Mutant melee fixture requires at least three metres between the boar and stalker");
		return false;
	}
	WorkerMutantMeleeProbe.emplace(*MutantLife, *TargetLife);
	return true;
}

bool xrServer::PublishWorkerMutantMeleeProbe(u64 Tick)
{
	if (!WorkerMutantMeleeProbe || WorkerMutantMeleeProbe->IsComplete())
	{
		return true;
	}
	const auto* Authority = WorkerTickAuthority();
	const auto Target = WorkerMutantMeleeProbe->TargetLife();
	auto* Object = Level().Objects.net_Find(Target.Id);
	const auto* Stalker = Object ? Object->cast_stalker() : nullptr;
	const auto* Mutant = FindWorkerMonster(WorkerMutantMeleeProbe->MutantLife());
	if (!Authority || !Mutant || !Stalker || !Stalker->Local() || Stalker->getDestroy() ||
		WorkerCombatantAt(Target.Id, u64(-1)) != Target)
	{
		Msg("! Mutant melee fixture lost an authored participant");
		return false;
	}
	const auto Evidence = WorkerMutantMeleeProbe->Publish(*Authority, Tick);
	if ((!Evidence || !Evidence->Melee) && (!Mutant->g_Alive() || !Stalker->g_Alive()))
	{
		Msg("! Mutant melee fixture lost a participant before the observed melee attack");
		return false;
	}
	if (Evidence)
	{
		if (Encounter)
		{
			using Mark = Multiplayer::WorkerEncounter::Mark;
			return (!Evidence->Seeded || ReportWorkerEncounter(Tick, Mark::Seeded)) &&
				(!Evidence->Steered || ReportWorkerEncounter(Tick, Mark::Steered)) &&
				(!Evidence->Melee || ReportWorkerEncounter(Tick, Mark::Melee)) &&
				(!Evidence->Missing || ReportWorkerEncounter(Tick, Mark::Missing));
		}
		const auto Trace = [&](const char* Phase) {
			Msg("COOP-004 worker mutant melee: map=%s phase=%s tick=%llu clients=%u",
				PreparedMapDescription.map_name, Phase, static_cast<unsigned long long>(Tick), GetClientsCount());
		};
		if (Evidence->Seeded) { Trace("seeded"); }
		if (Evidence->Steered) { Trace("steered"); }
		if (Evidence->Melee) { Trace("melee"); }
		if (Evidence->Missing) { Trace("missing"); }
		xrLogger::FlushLog();
	}
	return true;
}
