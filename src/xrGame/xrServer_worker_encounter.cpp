#include "StdAfx.h"
#include "xrServer.h"
#include "xrServer_Objects.h"
#include "Multiplayer/WorkerEncounterSpawn.h"

#include <algorithm>

namespace
{
using Multiplayer::WorkerEncounter;

const char* EncounterPhase(WorkerEncounter::Mark Evidence)
{
	using enum WorkerEncounter::Mark;
	switch (Evidence)
	{
	case Seeded: return "seeded";
	case Steered: return "steered";
	case Melee: return "melee";
	case Stalker: return "stalker";
	case Armed: return "armed";
	case Exploded: return "exploded";
	case Grenade: return "grenade";
	case Anomaly: return "anomaly";
	case Missing: return "missing";
	}
	return "";
}
}

std::optional<bool> xrServer::CaptureWorkerEncounterSpawn(xr_span<const u8> Packet)
{
	const auto Slot = Multiplayer::WorkerEncounterSpawnSlot(Packet);
	if (!Slot)
	{
		Msg("! Invalid spawn packet in combined worker encounter");
		return std::nullopt;
	}
	if (!*Slot)
	{
		return false;
	}
	auto& Stored = Encounter->Spawns[**Slot];
	if (!Stored.empty())
	{
		Msg("! Duplicate encounter participant %s", WorkerEncounter::FixtureNames[**Slot].data());
		return std::nullopt;
	}
	Stored.assign(Packet.begin(), Packet.end());
	return true;
}

bool xrServer::AdvanceWorkerEncounterBoundary()
{
	using namespace Multiplayer;
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return false;
	}
	const auto Stage = Encounter->Progress.OpenStage(Authority->CompletedFixedTick() + 1);
	if (!Stage)
	{
		return true;
	}

	for (const auto& Life : Encounter->Active)
	{
		if (!Life || WorkerCombatantAt(Life->Id, u64(-1)) != Life)
		{
			continue;
		}
		auto* Record = ID_to_entity(Life->Id);
		if (!Record)
		{
			return false;
		}
		if (Record->ID_Parent == u16(-1))
		{
			Perform_destroy(Record, net_flags(true, true));
		}
		else
		{
			const auto Parent = WorkerCombatantAt(Record->ID_Parent, u64(-1));
			if (!Parent || std::ranges::find(Encounter->Active, Parent) == Encounter->Active.end())
			{
				Msg("! Encounter participant became attached outside its fixture");
				return false;
			}
		}
	}
	WorkerMutantMeleeProbe.reset();
	WorkerStalkerProbe.reset();
	GrenadeProbe.reset();
	AnomalyDamageProbe.reset();
	Encounter->Active = {};

	const auto Offset = static_cast<std::size_t>(*Stage) * WorkerEncounter::ObjectsPerStage;
	const WorkerLocalEvent Authored{.Command = {WorkerLocalAction::Spawn, u16(-1)}};
	for (std::size_t Index = 0; Index < Encounter->Active.size(); ++Index)
	{
		const auto& Bytes = Encounter->Spawns[Offset + Index];
		NET_Packet Packet;
		Packet.construct(Bytes.data(), static_cast<unsigned>(Bytes.size()));
		u16 Type = 0;
		Packet.r_begin(Type);
		auto* Record = ProcessSpawnPacket(Packet, nullptr, false, nullptr, &Authored);
		const auto Life = Record ? WorkerCombatantAt(Record->ID, u64(-1)) : std::nullopt;
		if (!Life)
		{
			Msg("! Could not spawn encounter participant %s", WorkerEncounter::FixtureNames[Offset + Index].data());
			return false;
		}
		Encounter->Active[Index] = Life;
	}

	switch (*Stage)
	{
	case WorkerEncounter::Stage::Mutant: return SeedWorkerMutantMeleeProbe();
	case WorkerEncounter::Stage::Stalker: return SeedWorkerCombatProbe(true);
	case WorkerEncounter::Stage::Grenade: return SeedWorkerGrenadeProbe();
	case WorkerEncounter::Stage::Anomaly: return SeedWorkerAnomalyDamageProbe();
	}
	return false;
}

bool xrServer::ReportWorkerEncounter(u64 Tick, Multiplayer::WorkerEncounter::Mark Evidence)
{
	using Mark = Multiplayer::WorkerEncounter::Mark;
	auto& Progress = Encounter->Progress;
	if (Progress.IsFailed())
	{
		return true;
	}
	if (Evidence == Mark::Missing)
	{
		if (!Progress.HasEvidence())
		{
			Msg("! Combined encounter did not seed its first fixture");
			return false;
		}
		Progress.Fail();
	}
	else if (!Progress.Record(Tick, Evidence))
	{
		Msg("! Combined encounter received out-of-order stage evidence");
		return false;
	}
	Msg("COOP-004 worker encounter: map=%s phase=%s tick=%llu clients=%u", PreparedMapDescription.map_name,
		EncounterPhase(Evidence), static_cast<unsigned long long>(Tick), GetClientsCount());
	xrLogger::FlushLog();
	return true;
}

bool xrServer::FinishWorkerEncounterTick(u64 Tick)
{
	return !Encounter || !Encounter->Progress.Expired(Tick) ||
		ReportWorkerEncounter(Tick, Multiplayer::WorkerEncounter::Mark::Missing);
}
