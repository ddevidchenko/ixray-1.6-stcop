#include "StdAfx.h"
#include "xrServer.h"
#include "Grenade.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "xrServer_Objects_ALife_Monsters.h"

bool xrServer::SeedWorkerGrenadeProbe()
{
	const CSE_Abstract* Grenade = nullptr;
	const CSE_Abstract* Target = nullptr;
	for (const auto& [Id, Record] : entities)
	{
		if (Record->s_flags.test(M_SPAWN_OBJECT_PHANTOM | M_SPAWN_OBJECT_ASPLAYER))
		{
			continue;
		}
		if (xr_string_view(Record->name()) == "grenade_rgd5")
		{
			if (Grenade || Record->ID_Parent != u16(-1))
			{
				Msg("! Grenade probe requires one loose authored grenade_rgd5");
				return false;
			}
			Grenade = Record;
			continue;
		}
		const auto* Creature = Record->cast_creature_abstract();
		if (Creature && Creature->g_Alive())
		{
			if (Target || !smart_cast<const CSE_ALifeHumanStalker*>(Record))
			{
				Msg("! Grenade probe requires one authored live stalker");
				return false;
			}
			Target = Record;
		}
	}
	const auto GrenadeLife = Grenade ? WorkerCombatantAt(Grenade->ID, u64(-1)) : std::nullopt;
	const auto TargetLife = Target ? WorkerCombatantAt(Target->ID, u64(-1)) : std::nullopt;
	if (!GrenadeLife || !TargetLife)
	{
		Msg("! Grenade probe is missing a registered grenade or stalker");
		return false;
	}
	// The lone stalker is both the blast target and the credited initiator.
	GrenadeProbe.emplace(*GrenadeLife, *TargetLife, *TargetLife);
	return true;
}

bool xrServer::ArmWorkerGrenadeProbe(const Multiplayer::AuthoritativeMap& Authority)
{
	if (!GrenadeProbe || !GrenadeProbe->NeedsArming())
	{
		return true;
	}
	const auto GrenadeLife = GrenadeProbe->GrenadeLife();
	const auto TargetLife = GrenadeProbe->TargetLife();
	auto* Object = Level().Objects.net_Find(GrenadeLife.Id);
	auto* Grenade = Object ? smart_cast<CGrenade*>(Object) : nullptr;
	auto* TargetObject = Level().Objects.net_Find(TargetLife.Id);
	const auto* Target = TargetObject ? TargetObject->cast_stalker() : nullptr;
	if (!Grenade || !Grenade->Local() || Grenade->getDestroy() || Grenade->H_Parent() || !Target ||
		!Target->Local() || !Target->g_Alive() || Target->getDestroy() ||
		WorkerCombatantAt(GrenadeLife.Id, u64(-1)) != GrenadeLife || WorkerCombatantAt(TargetLife.Id, u64(-1)) != TargetLife)
	{
		Msg("! Grenade probe could not arm its live fixture");
		return false;
	}
	Grenade->SetInitiator(TargetLife.Id);
	Grenade->set_destroy_time(Multiplayer::WorkerGrenadeProbe::FuseMilliseconds);
	if (Grenade->FuseRemaining() != Multiplayer::WorkerGrenadeProbe::FuseMilliseconds)
	{
		Msg("! Grenade probe did not arm a one-second worker fuse");
		return false;
	}
	GrenadeProbe->ObserveArmed(Authority, GrenadeLife);
	return true;
}

bool xrServer::PublishWorkerGrenadeProbe(u64 Tick)
{
	using Mark = Multiplayer::WorkerGrenadeProbe::Mark;
	if (!GrenadeProbe || GrenadeProbe->IsComplete())
	{
		return true;
	}
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return false;
	}
	for (const auto Event : GrenadeProbe->Publish(*Authority, Tick))
	{
		if (Encounter && Event != Mark::WrongTick)
		{
			using EncounterMark = Multiplayer::WorkerEncounter::Mark;
			EncounterMark Phase = EncounterMark::Missing;
			switch (Event)
			{
			case Mark::Armed: Phase = EncounterMark::Armed; break;
			case Mark::Exploded: Phase = EncounterMark::Exploded; break;
			case Mark::Damage: Phase = EncounterMark::Grenade; break;
			default: break;
			}
			if (!ReportWorkerEncounter(Tick, Phase))
			{
				return false;
			}
			continue;
		}
		const char* Phase = "";
		switch (Event)
		{
		case Mark::Armed: Phase = "armed"; break;
		case Mark::Exploded: Phase = "exploded"; break;
		case Mark::Damage: Phase = "damage"; break;
		case Mark::Missing: Phase = "missing"; break;
		case Mark::WrongTick:
			Msg("! Grenade probe detonated outside its one-second deadline at tick %llu", static_cast<unsigned long long>(Tick));
			return false;
		}
		Msg("COOP-004 worker grenade: map=%s phase=%s tick=%llu clients=%u",
			PreparedMapDescription.map_name, Phase, static_cast<unsigned long long>(Tick), GetClientsCount());
		xrLogger::FlushLog();
	}
	return true;
}
