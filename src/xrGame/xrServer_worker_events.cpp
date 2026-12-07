#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "AnomalyZone.h"
#include "Weapon.h"
#include "xrServer_Objects_ALife_All.h"

bool xrServer::QueueWorkerLocalEvent(const NET_Packet& Packet)
{
	if (!StandaloneMapWorker)
	{
		return false;
	}

	static_assert(NET_PacketSizeLimit == Multiplayer::WorkerLocalPacketLimit);
	if (Packet.B.count >= NET_PacketSizeLimit)
	{
		Msg("! Invalid local gameplay packet size for the standalone map worker");
		return true;
	}

	const auto Queued = [&] {
		xrCriticalSectionGuard Guard(WorkerEventLock);
		return WorkerEvents.Push({Packet.B.data, Packet.B.count});
	}();
	if (!Queued && Queued.error() == Multiplayer::WorkerLocalError::Malformed)
	{
		Msg("! Invalid local gameplay packet for the standalone map worker");
	}
	return true;
}

bool xrServer::QueueWorkerEmissionRecovery(u64 Emission)
{
	const auto Queued = [&] {
		xrCriticalSectionGuard Guard(WorkerEventLock);
		return WorkerEvents.PushEmissionRecovery(Emission);
	}();
	if (!Queued)
	{
		Msg("! Could not queue emission recovery on the standalone map worker (reason=%u)", unsigned(Queued.error()));
	}
	return Queued.has_value();
}

bool xrServer::ApplyWorkerEventBatch(Multiplayer::WorkerLocalEventLane Lane)
{
	bool Reconciled = true;
	const auto Result = Multiplayer::DrainWorkerLocalBatch(Lane, [this](auto AccessQueue) {
		xrCriticalSectionGuard Guard(WorkerEventLock);
		return AccessQueue(WorkerEvents);
	}, [&](xr_span<const Multiplayer::WorkerLocalEvent> Batch) {
		if (Lane == Multiplayer::WorkerLocalEventLane::World)
		{
			Reconciled = Multiplayer::ApplyWorkerWorldBatch(Batch,
				[this](const auto& Event) { ApplyWorkerLocalEvent(Event); },
				[this] { return ReconcileWorkerObjects(); },
				[this](const auto& Event) { return ApplyWorkerEmissionRecovery(Event.Emission, Event.RegistryWatermark); });
			return;
		}
		for (const auto& Event : Batch)
		{
			ApplyWorkerLocalEvent(Event);
		}
	});
	if (!Result)
	{
		Msg("! Could not drain local gameplay events on the standalone map worker (reason=%u)", unsigned(Result.error()));
		return false;
	}
	return Reconciled;
}

bool xrServer::ApplyWorkerBoundary()
{
	return Multiplayer::RunWorkerMapBoundary([this] {
		return ApplyWorkerEventBatch(Multiplayer::WorkerLocalEventLane::World);
	}, [this] {
		AdvanceMapRules();
	}, [this] {
		VERIFY(verify_entities());
		return PrepareWorkerProbeTick() && ReconcileWorkerObjects();
	}, [this] {
		const auto Status = [&] {
			xrCriticalSectionGuard Guard(WorkerEventLock);
			return WorkerEvents.Status();
		}();
		if (!Status)
		{
			Msg("! Could not complete the standalone map worker boundary (reason=%u)", unsigned(Status.error()));
		}
		return Status.has_value();
	});
}

bool xrServer::ResolveWorkerCombat(bool EmissionImpact)
{
	ResolveWorkerProjectiles();
	if (!ResolveWorkerGrenades())
	{
		return false;
	}
	AdvanceWorkerZones();
	return (!EmissionImpact || QueueWorkerEmissionImpact()) && ApplyWorkerEventBatch(Multiplayer::WorkerLocalEventLane::Combat);
}

void xrServer::RegisterServerEntity(CSE_Abstract* Entity)
{
	const bool Inserted = entities.emplace(Entity->ID, Entity).second;
	if (Inserted && StandaloneMapWorker && WorkerRole(*Entity) != Multiplayer::WorkerObjectRole::Ignored)
	{
		u64 Birth;
		{
			xrCriticalSectionGuard Guard(WorkerEventLock);
			Birth = WorkerEvents.Register(Entity->ID);
		}
		if (const auto* Creature = Entity->cast_creature_abstract())
		{
			WorkerCombat.Register({Entity->ID, Birth}, Creature->g_Alive());
		}
	}
}

CSE_Abstract* xrServer::WorkerEventEntity(u16 Id, u64 Watermark)
{
	xrCriticalSectionGuard Guard(WorkerEventLock);
	return WorkerEvents.IsCurrent(Id, Watermark) ? ID_to_entity(Id) : nullptr;
}

bool xrServer::AttachWorkerObject(u16 Child, u16 Parent)
{
	const auto Life = WorkerCombatantAt(Child, u64(-1));
	if (!Level().AttachAuthoritativeObject(Child, Parent))
	{
		return false;
	}
	if (Life)
	{
		(void)WorkerAnomalies.ReleaseArtefact(*Life);
	}
	return true;
}

bool xrServer::LinkWorkerChild(CSE_Abstract& Parent, CSE_Abstract& Child)
{
	if (Child.ID_Parent != u16(-1) || std::ranges::find(Parent.children, Child.ID) != Parent.children.end())
	{
		return false;
	}
	Parent.children.push_back(Child.ID);
	Child.ID_Parent = Parent.ID;
	if (AttachWorkerObject(Child.ID, Parent.ID))
	{
		return true;
	}
	Child.ID_Parent = u16(-1);
	Parent.children.pop_back();
	return false;
}

bool xrServer::UnlinkWorkerChild(CSE_Abstract& Parent, CSE_Abstract& Child)
{
	if (Child.ID_Parent != Parent.ID ||
		std::ranges::find(Parent.children, Child.ID) == Parent.children.end())
	{
		return false;
	}

	game->OnDetach(Parent.ID, Child.ID);
	Child.ID_Parent = u16(-1);
	std::erase(Parent.children, Child.ID);
	return true;
}

void xrServer::ApplyWorkerLocalEvent(const Multiplayer::WorkerLocalEvent& Event)
{
	using enum Multiplayer::WorkerLocalAction;
	const auto& Command = Event.Command;
	auto* Target = WorkerEventEntity(Command.Target, Event.RegistryWatermark);
	if (!Target && (Command.Action != Spawn || Command.Target != u16(-1)))
	{
		return;
	}

	auto& Map = Level();
	switch (Command.Action)
	{
	case Spawn:
	{
		NET_Packet Packet;
		Packet.construct(Event.PacketBytes.data(), static_cast<unsigned>(Event.PacketBytes.size()));
		u16 Message;
		Packet.r_begin(Message);
		if (!ProcessSpawnPacket(Packet, nullptr, false, nullptr, &Event))
		{
			Msg("! Standalone map worker rejected a local spawn request");
		}
		break;
	}
	case Take:
	case ForcedTake:
	{
		auto* Item = WorkerEventEntity(Command.Item, Event.RegistryWatermark);
		// Native holders enforce their inventory rules. The arena's OnTouch
		// governs player pickups, and requires a participant for some items.
		if (Item)
		{
			LinkWorkerChild(*Target, *Item);
		}
		break;
	}
	case Drop:
	{
		auto* Item = WorkerEventEntity(Command.Item, Event.RegistryWatermark);
		auto* LiveItem = Item ? Map.Objects.net_Find(Item->ID) : nullptr;
		auto* LiveParent = Map.Objects.net_Find(Target->ID);
		if (Item && Item->ID_Parent == Target->ID && LiveItem && LiveParent && LiveItem->H_Parent() == LiveParent &&
			std::ranges::find(Target->children, Item->ID) != Target->children.end() &&
			Map.DetachAuthoritativeObject(Item->ID, Command.Value != 0))
		{
			UnlinkWorkerChild(*Target, *Item);
		}
		break;
	}
	case Destroy:
		if (Target->ID_Parent != u16(-1))
		{
			auto* Parent = ID_to_entity(Target->ID_Parent);
			if (!Parent || !UnlinkWorkerChild(*Parent, *Target))
			{
				break;
			}
		}
		Perform_destroy(Target, net_flags(true, true));
		break;
	case Hit:
		ApplyWorkerHit(*Target, Event);
		break;
	case Death:
		ApplyWorkerDeath(*Target, Event);
		break;
	case WeaponState:
	{
		auto* Object = Map.Objects.net_Find(Target->ID);
		auto* GameObject = Object ? Object->cast_game_object() : nullptr;
		auto* Weapon = GameObject ? GameObject->cast_weapon() : nullptr;
		if (Weapon && Weapon->Local() && !Weapon->getDestroy() && Command.Value <= CWeapon::eSuicideStop)
		{
			NET_Packet Packet;
			Packet.write_start();
			Packet.w_u8(Command.Value);
			Packet.read_start();
			Weapon->OnEvent(Packet, GE_WPN_STATE_CHANGE);
		}
		break;
	}
	case EmissionRecovery:
		break;
	case ZoneState:
	{
		auto* Object = Map.Objects.net_Find(Target->ID);
		auto* GameObject = Object ? Object->cast_game_object() : nullptr;
		auto* Zone = GameObject ? GameObject->cast_anomaly_zone() : nullptr;
		if (Zone && Command.Value < CAnomalyZone::eZoneStateMax)
		{
			NET_Packet Packet;
			Packet.write_start();
			Packet.w_u8(Command.Value);
			Packet.read_start();
			Zone->OnEvent(Packet, GE_ZONE_STATE_CHANGE);
		}
		break;
	}
	}
}

