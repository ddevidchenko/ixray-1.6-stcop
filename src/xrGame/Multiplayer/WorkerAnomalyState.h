#pragma once

#include "WorkerObjectLifetime.h"

#include <limits>
#include <optional>
#include <unordered_map>
#include <utility>

namespace Multiplayer
{
struct WorkerAnomalySpawnSlot
{
	WorkerObjectLifetime Zone;
	u64 Serial;
	bool operator==(const WorkerAnomalySpawnSlot&) const = default;
};

struct WorkerAnomalySpawnSite
{
	u32 Layer;
	u32 Patrol;
	bool operator==(const WorkerAnomalySpawnSite&) const = default;
};

struct WorkerAnomalyArtefact
{
	WorkerObjectLifetime Zone;
	WorkerAnomalySpawnSite Site;
	bool operator==(const WorkerAnomalyArtefact&) const = default;
};

struct WorkerAnomalyZoneStatus
{
	u32 ActiveLayer;
	u32 Pending;
	u32 Live;
	bool operator==(const WorkerAnomalyZoneStatus&) const = default;
};

// The map lane supplies current registry lives and finishes spawns after live reconciliation.
template <class Definition, template <class, class> class Table>
class WorkerAnomalyState
{
public:
	WorkerAnomalyState() = default;
	WorkerAnomalyState(const WorkerAnomalyState&) = delete;
	WorkerAnomalyState& operator=(const WorkerAnomalyState&) = delete;

	[[nodiscard]] bool RegisterZone(WorkerObjectLifetime Life, Definition Authored, u32 InitialLayer)
	{
		if (!Life.IsAssigned() || InitialLayer >= Authored.Layers.size() || Artefacts.contains(Life.Id))
		{
			return false;
		}
		return Zones.try_emplace(Life.Id, ZoneEntry{Life.Birth, std::move(Authored), InitialLayer}).second;
	}

	template <class Visit>
	void VisitZones(Visit VisitLife) const
	{
		for (const auto& [Id, Zone] : Zones)
		{
			VisitLife(WorkerObjectLifetime{Id, Zone.Birth});
		}
	}

	[[nodiscard]] bool SetActiveLayer(WorkerObjectLifetime Life, u32 Layer)
	{
		auto* Zone = FindZone(Life);
		if (!Zone || Layer >= Zone->Authored.Layers.size())
		{
			return false;
		}
		if (Zone->Layer != Layer)
		{
			Zone->Pending.clear();
			Zone->Layer = Layer;
		}
		return true;
	}

	[[nodiscard]] const Definition* FindDefinition(WorkerObjectLifetime Life) const
	{
		const auto* Zone = FindZone(Life);
		return Zone ? &Zone->Authored : nullptr;
	}

	[[nodiscard]] std::optional<WorkerAnomalyZoneStatus> Status(WorkerObjectLifetime Life) const
	{
		if (const auto* Zone = FindZone(Life))
		{
			return WorkerAnomalyZoneStatus{Zone->Layer, static_cast<u32>(Zone->Pending.size()), Zone->Live};
		}
		return std::nullopt;
	}

	[[nodiscard]] std::optional<WorkerAnomalySpawnSlot> ReserveSpawn(WorkerObjectLifetime Life, u32 Patrol)
	{
		auto* Zone = FindZone(Life);
		if (!Zone)
		{
			return std::nullopt;
		}
		const auto& Layer = Zone->Authored.Layers[Zone->Layer];
		if (Patrol >= Layer.Patrols.size() || u64{Zone->Live} + Zone->Pending.size() >= Layer.MaxArtefacts ||
			LastSerial == (std::numeric_limits<u64>::max)())
		{
			return std::nullopt;
		}
		const WorkerAnomalySpawnSlot Slot{Life, ++LastSerial};
		Zone->Pending.emplace(Slot.Serial, WorkerAnomalySpawnSite{Zone->Layer, Patrol});
		return Slot;
	}

	[[nodiscard]] std::optional<WorkerAnomalySpawnSite> PendingSite(WorkerAnomalySpawnSlot Slot) const
	{
		const auto* Zone = FindZone(Slot.Zone);
		if (!Zone)
		{
			return std::nullopt;
		}
		const auto Site = Zone->Pending.find(Slot.Serial);
		return Site == Zone->Pending.end() ? std::nullopt : std::optional(Site->second);
	}

	[[nodiscard]] bool FinishSpawn(WorkerAnomalySpawnSlot Slot, std::optional<WorkerObjectLifetime> Item)
	{
		auto* Zone = FindZone(Slot.Zone);
		if (!Zone)
		{
			return false;
		}
		const auto Pending = Zone->Pending.find(Slot.Serial);
		if (Pending == Zone->Pending.end())
		{
			return false;
		}
		if (Item)
		{
			if (!Item->IsAssigned() || Zones.contains(Item->Id) ||
				!Artefacts.try_emplace(Item->Id, ArtefactEntry{Item->Birth, {Slot.Zone, Pending->second}}).second)
			{
				return false;
			}
			++Zone->Live;
		}
		Zone->Pending.erase(Pending);
		return true;
	}

	[[nodiscard]] std::optional<WorkerAnomalyArtefact> FindArtefact(WorkerObjectLifetime Item) const
	{
		const auto Entry = Artefacts.find(Item.Id);
		return Entry != Artefacts.end() && Entry->second.Birth == Item.Birth ? std::optional(Entry->second.Ownership) : std::nullopt;
	}

	[[nodiscard]] bool ReleaseArtefact(WorkerObjectLifetime Item)
	{
		const auto Ownership = FindArtefact(Item);
		if (!Ownership)
		{
			return false;
		}
		--FindZone(Ownership->Zone)->Live;
		Artefacts.erase(Item.Id);
		return true;
	}

	void RetireObject(WorkerObjectLifetime Life)
	{
		if (FindZone(Life))
		{
			std::erase_if(Artefacts, [&](const auto& Entry) { return Entry.second.Ownership.Zone == Life; });
			Zones.erase(Life.Id);
		}
		else
		{
			(void)ReleaseArtefact(Life);
		}
	}

	void Clear()
	{
		Artefacts.clear();
		Zones.clear();
	}

private:
	struct ZoneEntry
	{
		u64 Birth;
		Definition Authored;
		u32 Layer;
		u32 Live = 0;
		Table<u64, WorkerAnomalySpawnSite> Pending{};
	};

	struct ArtefactEntry
	{
		u64 Birth;
		WorkerAnomalyArtefact Ownership;
	};

	[[nodiscard]] const ZoneEntry* FindZone(WorkerObjectLifetime Life) const
	{
		const auto Entry = Zones.find(Life.Id);
		return Entry != Zones.end() && Entry->second.Birth == Life.Birth ? &Entry->second : nullptr;
	}

	[[nodiscard]] ZoneEntry* FindZone(WorkerObjectLifetime Life)
	{
		return const_cast<ZoneEntry*>(std::as_const(*this).FindZone(Life));
	}

	u64 LastSerial = 0;
	Table<u16, ZoneEntry> Zones;
	Table<u16, ArtefactEntry> Artefacts;
};
}
