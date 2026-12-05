#pragma once

#include "WorkerAnomalyState.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <algorithm>

namespace Multiplayer
{
struct WorkerRecoveryZone
{
	WorkerObjectLifetime Life;
	u32 Layer;
	bool Refresh;
};

struct WorkerRecoverySpawn
{
	WorkerObjectLifetime Zone;
	u32 Layer;
	u32 Patrol;
	xr_string_view Section;
};

template <template <class> class List, template <class, class> class FieldMap>
struct WorkerAnomalyRecoveryPlan
{
	template <class T>
	using Entries = List<T>;

	List<WorkerRecoveryZone> Zones;
	FieldMap<xr_string_view, bool> Fields;
	List<WorkerRecoverySpawn> Spawns;
};

template <class Plan, class Owner, class IsEligible, class Roll>
[[nodiscard]] std::optional<Plan> PlanWorkerAnomalyRecovery(const Owner& State, IsEligible Eligible, Roll Pick, std::size_t SpawnLimit)
{
	Plan Result;
	State.VisitZones([&](WorkerObjectLifetime Life) { Result.Zones.push_back({Life, 0, false}); });
	std::ranges::sort(Result.Zones, {}, [](const WorkerRecoveryZone& Zone) { return Zone.Life.Id; });

	for (auto& Zone : Result.Zones)
	{
		const auto& Definition = *State.FindDefinition(Zone.Life);
		const auto Status = *State.Status(Zone.Life);
		Zone.Refresh = Eligible(Zone.Life);
		Zone.Layer = Zone.Refresh ? Pick(static_cast<u32>(Definition.Layers.size())) : Status.ActiveLayer;
		if (!Zone.Refresh)
		{
			continue;
		}
		for (const auto& Layer : Definition.Layers)
		{
			for (const auto& Field : Layer.Fields)
			{
				Result.Fields.try_emplace(Field, false);
			}
			for (const auto& Mine : Layer.Mines)
			{
				Result.Fields.try_emplace(Mine, false);
			}
		}

		const auto& Layer = Definition.Layers[Zone.Layer];
		const u64 Occupied = u64{Status.Live} + (Zone.Layer == Status.ActiveLayer ? Status.Pending : 0);
		if (Occupied >= Layer.MaxArtefacts || Layer.Patrols.empty())
		{
			continue;
		}
		u32 TotalWeight = 0;
		for (const auto& Artefact : Layer.Artefacts)
		{
			TotalWeight += Artefact.Weight;
		}
		if (!TotalWeight)
		{
			continue;
		}
		const u32 Attempts = std::min(Layer.RespawnTries, Layer.MaxArtefacts - static_cast<u32>(Occupied));
		if (Attempts > SpawnLimit - Result.Spawns.size())
		{
			return std::nullopt;
		}
		for (u32 Attempt = 0; Attempt < Attempts; ++Attempt)
		{
			u32 Weight = Pick(TotalWeight);
			for (const auto& Artefact : Layer.Artefacts)
			{
				if (Weight < Artefact.Weight)
				{
					Result.Spawns.push_back({Zone.Life, Zone.Layer, Pick(static_cast<u32>(Layer.Patrols.size())), Artefact.Section});
					break;
				}
				Weight -= Artefact.Weight;
			}
		}
	}

	// Another live zone can keep a shared field enabled, including a zone born after admission.
	const auto Enable = [&](const auto& Names) {
		for (const auto& Name : Names)
		{
			if (auto Field = Result.Fields.find(Name); Field != Result.Fields.end())
			{
				Field->second = true;
			}
		}
	};
	for (const auto& Zone : Result.Zones)
	{
		const auto& Layer = State.FindDefinition(Zone.Life)->Layers[Zone.Layer];
		Enable(Layer.Fields);
		Enable(Layer.Mines);
	}
	return Result;
}

template <class Plan, class Owner, class Create, class Reconcile, class Confirm>
[[nodiscard]] bool ApplyWorkerRecoverySpawns(const Plan& Recovery, Owner& State, Create CreateRecord, Reconcile ReconcileLive, Confirm ConfirmLive)
{
	struct PendingSpawn
	{
		WorkerAnomalySpawnSlot Slot;
		WorkerObjectLifetime Item;
	};
	typename Plan::template Entries<PendingSpawn> Pending;
	for (const auto& Spawn : Recovery.Spawns)
	{
		const auto Status = State.Status(Spawn.Zone);
		if (!Status || Status->ActiveLayer != Spawn.Layer)
		{
			continue;
		}
		if (const auto Slot = State.ReserveSpawn(Spawn.Zone, Spawn.Patrol))
		{
			if (const auto Item = CreateRecord(Spawn))
			{
				Pending.push_back({*Slot, *Item});
			}
			else
			{
				(void)State.FinishSpawn(*Slot, std::nullopt);
			}
		}
	}
	if (Pending.empty())
	{
		return true;
	}

	bool Complete = ReconcileLive();
	for (const auto& [Slot, Item] : Pending)
	{
		if (Complete && ConfirmLive(Item) && State.FinishSpawn(Slot, Item))
		{
			continue;
		}
		Complete = false;
		(void)State.FinishSpawn(Slot, std::nullopt);
	}
	return Complete;
}
}
