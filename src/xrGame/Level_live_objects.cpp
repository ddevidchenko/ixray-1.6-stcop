#include "StdAfx.h"
#include "Level.h"
#include "Actor.h"
#include "xrServer_Objects_ALife_All.h"
#include "../xrEngine/CustomHUD.h"
#include "InventoryBox.h"
#include "Multiplayer/LiveObjectLifecycle.h"
#include "Multiplayer/StalkerNavigation.h"

namespace
{
class LevelObjectStore
{
public:
	explicit LevelObjectStore(CObjectList& List, bool WorkerActor = false, Multiplayer::EntityRef Replica = {})
		: Objects(List), WorkerActor(WorkerActor), Replica(Replica) {}

	CObject* Find(u16 Id) const { return Objects.net_Find(Id); }
	static CObject* ParentOf(CObject& Object) { return Object.H_Parent(); }
	static bool IsDestroying(const CObject& Object) { return Object.getDestroy(); }

	CObject* Spawn(CSE_Abstract& Record)
	{
		auto* Object = Objects.Create(Record.s_name.c_str());
		if ((WorkerActor || Replica.IsAssigned()) && Object)
		{
			auto* Actor = Object->cast_actor();
			if (!Actor)
			{
				Objects.DiscardFailedSpawn(*Object);
				Msg("! Co-op actor record produced a non-actor object");
				return nullptr;
			}
			if (WorkerActor)
			{
				Actor->SetWorkerOwned();
			}
			else
			{
				Actor->SetCoopReplica(Replica);
			}
		}
		if (Object && Object->net_Spawn(&Record))
		{
			return Object;
		}
		if (Object)
		{
			Objects.DiscardFailedSpawn(*Object);
		}
		Msg("! Failed to spawn entity '%s'", Record.s_name.c_str());
		return nullptr;
	}

	bool HasChildren(const CObject& Parent) const
	{
		for (u32 Index = 0; Index < Objects.o_count(); ++Index)
		{
			if (Objects.o_get_by_iterator(Index)->H_Parent() == &Parent)
			{
				return true;
			}
		}
		return false;
	}

	bool Attach(CObject& Parent, CObject& Child) const
	{
		if ((Parent.cast_inventory_box() || Parent.cast_inventory_owner()) && !Child.cast_inventory_item())
		{
			return false;
		}
		ApplyOwnership(Parent, Child, GE_OWNERSHIP_TAKE);
		return Child.H_Parent() == &Parent;
	}

	bool DetachForRemoval(CObject& Parent, CObject& Child) const
	{
		return Detach(Parent, Child, true);
	}

	static bool Detach(CObject& Parent, CObject& Child, bool Removing)
	{
		ApplyOwnership(Parent, Child, GE_OWNERSHIP_REJECT, Removing);
		return Child.H_Parent() == nullptr;
	}

	static void ScheduleRemoval(CObject& Object) { Object.setDestroy(true); }

private:
	static void ApplyOwnership(CObject& Parent, const CObject& Child, u16 Event, bool Removing = false)
	{
		if (auto* GameParent = Parent.cast_game_object())
		{
			NET_Packet Packet;
			Packet.write_start();
			Packet.w_u16(Child.ID());
			if (Removing)
			{
				Packet.w_u8(1); // The child is being removed. Do not create a dropped physics shell.
			}
			Packet.read_start();
			GameParent->OnEvent(Packet, Event);
		}
	}

	CObjectList& Objects;
	bool WorkerActor;
	Multiplayer::EntityRef Replica;
};
}

bool CLevel::CanManageAuthoritativeObjects()
{
	return IsServer() && !game && MapPhysicsCommander;
}

CObject* CLevel::CreateLiveObject(CSE_Abstract& Record)
{
	return LevelObjectStore(Objects).Spawn(Record);
}

bool CLevel::SpawnAuthoritativeObject(CSE_Abstract& Record, bool WorkerActor)
{
	const bool IsActor = smart_cast<CSE_ALifeCreatureActor*>(&Record) != nullptr;
	if (!CanManageAuthoritativeObjects() || IsActor != WorkerActor ||
		(!WorkerActor && Record.s_flags.is(M_SPAWN_OBJECT_ASPLAYER)) ||
		!StalkerNavigation::CanSpawn(Record))
	{
		return false;
	}

	const auto Flags = Record.s_flags;
	const xr_scope_exit RestoreFlags([&] { Record.s_flags = Flags; });
	Record.s_flags.set(M_SPAWN_OBJECT_LOCAL, true);
	if (WorkerActor)
	{
		Record.s_flags.set(M_SPAWN_OBJECT_ASPLAYER, false);
	}
	LevelObjectStore Store(Objects, WorkerActor);
	return Multiplayer::LiveObjects::Spawn(Store, Record, Record.ID, Record.ID_Parent,
		Flags.is(M_SPAWN_OBJECT_PHANTOM));
}

bool CLevel::SpawnCoopActorReplica(CSE_Abstract& Record, Multiplayer::EntityRef Body)
{
	if (!bReady || Server || g_dedicated_server || !Body.IsAssigned() || Body.ObjectId != Record.ID ||
		Record.ID_Parent != u16(-1) || !smart_cast<CSE_ALifeCreatureActor*>(&Record))
	{
		return false;
	}
	const auto Flags = Record.s_flags;
	const xr_scope_exit RestoreFlags([&] { Record.s_flags = Flags; });
	Record.s_flags.set(M_SPAWN_OBJECT_LOCAL | M_SPAWN_OBJECT_ASPLAYER, false);
	LevelObjectStore Store(Objects, false, Body);
	return Multiplayer::LiveObjects::Spawn(Store, Record, Record.ID, Record.ID_Parent,
		Flags.is(M_SPAWN_OBJECT_PHANTOM));
}

bool CLevel::RemoveCoopActorReplica(Multiplayer::EntityRef Body)
{
	auto* Actor = FindCoopReplica(Body);
	LevelObjectStore Store(Objects);
	if (!Actor || !Multiplayer::LiveObjects::Remove(Store, Body.ObjectId))
	{
		return false;
	}
	ForgetCoopReplica(*Actor);
	return true;
}

bool CLevel::AttachAuthoritativeObject(u16 ChildId, u16 ParentId)
{
	LevelObjectStore Store(Objects);
	return CanManageAuthoritativeObjects() && Multiplayer::LiveObjects::Attach(Store, ChildId, ParentId);
}

bool CLevel::RemoveAuthoritativeObject(u16 Id)
{
	LevelObjectStore Store(Objects);
	return CanManageAuthoritativeObjects() && Multiplayer::LiveObjects::Remove(Store, Id);
}

bool CLevel::DetachAuthoritativeObject(u16 Id, bool Removing)
{
	auto* Child = Objects.net_Find(Id);
	if (!CanManageAuthoritativeObjects() || !Child || Child->getDestroy())
	{
		return false;
	}
	auto* Parent = Child->H_Parent();
	return !Parent || LevelObjectStore::Detach(*Parent, *Child, Removing);
}

const char* CLevel::ProbeLiveObjects()
{
	constexpr u16 BoxId = 0xfffd;
	constexpr u16 ItemId = 0xfffe;
	if (game || g_hud || Objects.o_count() != 0 || !physics_world() || Server->GetClientsCount() != 0 ||
		Server->ID_to_entity(BoxId) || Server->ID_to_entity(ItemId) ||
		!pSettings->line_exist("inventory_box", "class") || !pSettings->line_exist("bandage", "class"))
	{
		return "fixture_error";
	}

	auto* BoxRecord = F_entity_Create("inventory_box");
	auto* ItemRecord = F_entity_Create("bandage");
	const xr_scope_exit ReleaseFixture([&] {
		if (ItemRecord)
		{
			F_entity_Destroy(ItemRecord);
		}
		if (BoxRecord)
		{
			F_entity_Destroy(BoxRecord);
		}
	});
	if (!BoxRecord || !ItemRecord || !smart_cast<CSE_ALifeInventoryBox*>(BoxRecord) || !ItemRecord->cast_inventory_item())
	{
		return "fixture_error";
	}

	BoxRecord->ID = BoxId;
	ItemRecord->ID = ItemId;
	ObjectSpace.GetBoundingVolume().getcenter(BoxRecord->o_Position);
	ItemRecord->o_Position = BoxRecord->o_Position;
	const bool Spawned = SpawnAuthoritativeObject(*BoxRecord) && SpawnAuthoritativeObject(*ItemRecord);
	auto* BoxObject = Objects.net_Find(BoxId);
	auto* Box = BoxObject ? BoxObject->cast_inventory_box() : nullptr;
	auto* Item = Objects.net_Find(ItemId);
	const bool Attached = Spawned && Box && Item && BoxObject->Local() && Item->Local() &&
		AttachAuthoritativeObject(ItemId, BoxId) && Item->H_Parent() == BoxObject && !Box->IsEmpty();
	const bool ParentProtected = Attached && !RemoveAuthoritativeObject(BoxId);

	const bool RemovedItem = RemoveAuthoritativeObject(ItemId);
	Objects.FlushDestroyedObjects();
	auto* RemainingBoxObject = Objects.net_Find(BoxId);
	auto* RemainingBox = RemainingBoxObject ? RemainingBoxObject->cast_inventory_box() : nullptr;
	const bool ItemGone = RemovedItem && !Objects.net_Find(ItemId) && RemainingBox && RemainingBox->IsEmpty();
	const bool RemovedBox = RemoveAuthoritativeObject(BoxId);
	Objects.FlushDestroyedObjects();

	CHECK_OR_EXIT(Objects.o_count() == 0, "COOP-003 live object probe failed to clean up its fixture");
	return Attached && ParentProtected && ItemGone && RemovedBox && !Objects.net_Find(BoxId) && !game && !g_hud
		? "ready" : "failed";
}

