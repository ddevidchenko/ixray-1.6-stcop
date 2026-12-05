#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "InventoryBox.h"
#include "xrServer_Objects_ALife_All.h"

bool xrServer::TickWorkerEventProbe()
{
	auto& Map = Level();
	const auto BoxId = WorkerProbe.Box;
	const auto ItemId = WorkerProbe.Item;
	const auto Trace = [&](const char* Phase) {
		Msg("COOP-003 local events: map=%s phase=%s tick=%u clients=%u",
			PreparedMapDescription.map_name, Phase, WorkerProbe.Tick, GetClientsCount());
	};

	auto* BoxRecord = ID_to_entity(BoxId);
	auto* BoxObject = Map.Objects.net_Find(BoxId);
	auto* Box = BoxObject ? BoxObject->cast_inventory_box() : nullptr;
	auto* Item = ID_to_entity(ItemId);
	auto* LiveItem = Map.Objects.net_Find(ItemId);
	if (WorkerProbe.Phase == WorkerProbePhase::EventDestroy)
	{
		if (BoxRecord || Box || Item || LiveItem || ID_to_entity(WorkerProbe.SpawnedItem) ||
			Map.Objects.net_Find(WorkerProbe.SpawnedItem))
		{
			return false;
		}
		Trace("destroyed");
		WorkerProbe.Phase = WorkerProbePhase::Complete;
		return true;
	}
	if (!BoxRecord || !Box || !Item || !LiveItem || !Box->Local() || !LiveItem->Local())
	{
		return false;
	}

	const auto IsHeld = [&](u16 Id) {
		const auto* Object = Map.Objects.net_Find(Id);
		const auto* Record = ID_to_entity(Id);
		return Object && Record && Record->ID_Parent == BoxId && Object->H_Parent() == BoxObject &&
			std::ranges::find(Box->m_items, Id) != Box->m_items.end();
	};
	const auto SendOwnership = [&](u16 Event) {
		NET_Packet Packet;
		game->u_EventGen(Packet, Event, BoxId);
		Packet.w_u16(ItemId);
		game->u_EventSend(Packet);
	};

	switch (WorkerProbe.Phase)
	{
	case WorkerProbePhase::Initial:
		if (!IsHeld(ItemId) || BoxRecord->children.size() != 1)
		{
			return false;
		}
		Map.SpawnItem("bandage", BoxObject->Position(), u32(-1), BoxId);
		if (BoxRecord->children.size() != 1)
		{
			return false;
		}
		Trace("queued");
		WorkerProbe.Phase = WorkerProbePhase::EventSpawn;
		return true;
	case WorkerProbePhase::EventSpawn:
		if (!IsHeld(ItemId))
		{
			return false;
		}
		if (BoxRecord->children.size() == 1)
		{
			Trace("missing");
			WorkerProbe.Phase = WorkerProbePhase::Complete;
			return true;
		}
		if (BoxRecord->children.size() != 2 || Box->m_items.size() != 2)
		{
			return false;
		}
		WorkerProbe.SpawnedItem = BoxRecord->children[1];
		if (WorkerProbe.SpawnedItem == ItemId || !IsHeld(WorkerProbe.SpawnedItem))
		{
			return false;
		}
		Trace("spawned");
		SendOwnership(GE_OWNERSHIP_REJECT);
		WorkerProbe.Phase = WorkerProbePhase::EventDrop;
		return Item->ID_Parent == BoxId && LiveItem->H_Parent() == BoxObject;
	case WorkerProbePhase::EventDrop:
		if (Item->ID_Parent != u16(-1) || LiveItem->H_Parent() || !IsHeld(WorkerProbe.SpawnedItem) ||
			BoxRecord->children.size() != 1 || Box->m_items.size() != 1)
		{
			return false;
		}
		Trace("dropped");
		SendOwnership(GE_OWNERSHIP_TAKE);
		WorkerProbe.Phase = WorkerProbePhase::EventTake;
		return Item->ID_Parent == u16(-1) && !LiveItem->H_Parent();
	case WorkerProbePhase::EventTake:
		if (!IsHeld(ItemId) || !IsHeld(WorkerProbe.SpawnedItem) ||
			BoxRecord->children.size() != 2 || Box->m_items.size() != 2)
		{
			return false;
		}
		Trace("taken");
		Box->DestroyObject();
		WorkerProbe.Phase = WorkerProbePhase::EventDestroy;
		return ID_to_entity(BoxId) && Map.Objects.net_Find(BoxId);
	default:
		return false;
	}
}

