#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "AnomalyZone.h"
#include "Artefact.h"
#include "ai_space.h"
#include "patrol_path.h"
#include "patrol_path_storage.h"
#include "xrServer_Objects_ALife_Items.h"
#include "Multiplayer/WorkerAnomalyRecovery.h"

#include <iterator>
#include <random>

namespace
{
template <class K, class V>
using WorkerRecoveryFields = xr_map<K, V>;
using WorkerRecoveryPlan = Multiplayer::WorkerAnomalyRecoveryPlan<Multiplayer::WorkerAnomalyList, WorkerRecoveryFields>;

struct ArtefactPlacement
{
	const xr_string* Patrol;
	u32 Point;
	Fvector Force;
};
}

bool xrServer::ApplyWorkerEmissionRecovery(u64 Emission, u64 Watermark)
{
	using namespace Multiplayer;

	std::minstd_rand Random(static_cast<u32>(Emission ^ (Emission >> 32)));
	const auto Pick = [&](u32 Count) { return std::uniform_int_distribution<u32>(0, Count - 1)(Random); };
	const auto Recovery = PlanWorkerAnomalyRecovery<WorkerRecoveryPlan>(WorkerAnomalies,
		[this, Watermark](WorkerObjectLifetime Life) { return WorkerCombatantAt(Life.Id, Watermark) == Life; },
		Pick, WorkerLocalEventLimit);
	if (!Recovery)
	{
		Msg("! Standalone map worker exceeded the emission recovery spawn budget");
		return false;
	}

	for (const auto& Zone : Recovery->Zones)
	{
		if (Zone.Refresh && !WorkerAnomalies.SetActiveLayer(Zone.Life, Zone.Layer))
		{
			return false;
		}
	}

	auto& Objects = Level().Objects;
	if (!Recovery->Fields.empty())
	{
		for (u32 Index = 0; Index < Objects.o_count(); ++Index)
		{
			auto* Object = Objects.o_get_by_iterator(Index);
			auto* GameObject = Object->cast_game_object();
			auto* Field = GameObject ? GameObject->cast_anomaly_zone() : nullptr;
			if (!Field || !Field->Local() || !Field->Ready() || Field->getDestroy() || Field->object_removed() ||
				Objects.net_Find(Field->ID()) != Field || !WorkerCombatantAt(Field->ID(), Watermark))
			{
				continue;
			}
			const auto State = Recovery->Fields.find(Field->cName().c_str());
			if (State != Recovery->Fields.end() && Field->IsEnabled() != State->second)
			{
				const auto Value = State->second ? CAnomalyZone::eZoneStateIdle : CAnomalyZone::eZoneStateDisabled;
				ApplyWorkerLocalEvent({{WorkerLocalAction::ZoneState, Field->ID(), u16(-1), u8(Value)}, Watermark, {}});
			}
		}
	}

	xr_hash_map<u16, ArtefactPlacement> Placements;
	const auto Create = [&](const WorkerRecoverySpawn& Spawn) -> std::optional<WorkerObjectLifetime> {
		const auto& Layer = WorkerAnomalies.FindDefinition(Spawn.Zone)->Layers[Spawn.Layer];
		const auto& Patrol = Layer.Patrols[Spawn.Patrol];
		const auto* Path = ai().patrol_paths().path(Patrol.c_str(), true);
		if (!Path || Path->vertices().empty())
		{
			return std::nullopt;
		}
		const auto Vertex = std::next(Path->vertices().begin(), Pick(static_cast<u32>(Path->vertices().size())));
		const auto& Point = Vertex->second->data();

		const auto Destroy = [](CSE_Abstract* Record) { F_entity_Destroy(Record); };
		std::unique_ptr<CSE_Abstract, decltype(Destroy)> Record(entity_Create(Spawn.Section.data()), Destroy);
		auto* Item = smart_cast<CSE_ALifeItemArtefact*>(Record.get());
		if (!Item || !Item->match_configuration())
		{
			return std::nullopt;
		}
		Item->o_Position = Point.position();
		Item->m_tNodeID = Point.level_vertex_id();
		Item->m_tGraphID = Point.game_vertex_id();
		Item->m_gameType.m_GameType.assign(static_cast<u16>(game->Type()));
		if (!RegisterWorkerRecord(*Item, false))
		{
			return std::nullopt;
		}
		Record.release();
		const auto Life = WorkerCombatantAt(Item->ID, u64(-1));
		if (!Life)
		{
			Perform_destroy(Item, net_flags(true, true));
			return std::nullopt;
		}
		Placements.emplace(Life->Id, ArtefactPlacement{&Patrol, Vertex->first, Fvector().set(Layer.ForceXZ, Layer.ForceY, Layer.ForceXZ)});
		return Life;
	};
	const auto Confirm = [&](WorkerObjectLifetime Life) {
		auto* Object = Objects.net_Find(Life.Id);
		auto* Artefact = Object ? Object->cast_artefact() : nullptr;
		if (!Artefact || !Artefact->Local() || !Artefact->Ready() || Artefact->getDestroy() || Artefact->object_removed() ||
			Artefact->H_Parent() || WorkerCombatantAt(Life.Id, u64(-1)) != Life)
		{
			return false;
		}
		const auto& [Patrol, Point, Force] = Placements.at(Life.Id);
		Artefact->FollowByPath(Patrol->c_str(), static_cast<int>(Point), Force);
		return true;
	};
	if (!ApplyWorkerRecoverySpawns(*Recovery, WorkerAnomalies, Create, [this] { return ReconcileWorkerObjects(); }, Confirm))
	{
		Msg("! Could not reconcile the emission recovery artefacts on the standalone map worker");
		return false;
	}
	return true;
}
