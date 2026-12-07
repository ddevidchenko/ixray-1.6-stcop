#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "Inventory.h"
#include "WeaponMagazined.h"
#include "WeaponAmmo.h"
#include "eatable_item.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"

namespace
{
using namespace Multiplayer;

struct SurvivorRecordDeleter
{
	void operator()(CSE_Abstract* Record) const { F_entity_Destroy(Record); }
};

using SurvivorItemRecord = std::unique_ptr<CSE_Abstract, SurvivorRecordDeleter>;

int SurvivorPlacementOrder(const SurvivorItem& Item)
{
	if (Item.Place != SurvivorItemPlace::Slot)
	{
		return 2;
	}
	// The outfit and backpack may change which items the inventory can hold.
	return Item.Slot == OUTFIT_SLOT || Item.Slot == BACKPACK_SLOT ? 0 : 1;
}

std::optional<SurvivorWeapon> CaptureSurvivorWeapon(CWeapon& Weapon)
{
	const auto UsesAmmoType = [](const auto& Cartridges, u8 AmmoType) {
		return std::ranges::all_of(Cartridges, [AmmoType](const CCartridge& Cartridge) {
			return Cartridge.m_LocalAmmoType == AmmoType;
		});
	};

	// A loaded launcher has a separate world object. A mixed magazine needs
	// the ordered cartridge types. Neither is represented in v1.
	if (Weapon.IsGrenadeMode() || Weapon.AmmoElapsed.GrenadeElapsed ||
		!UsesAmmoType(Weapon.m_magazine, Weapon.AmmoType.MagazineType) ||
		!UsesAmmoType(Weapon.m_chamber, Weapon.m_ChamberAmmoType))
	{
		return std::nullopt;
	}

	const auto* Magazined = Weapon.cast_weapon_magazined();
	return SurvivorWeapon{
		.Magazine = Weapon.AmmoElapsed.MagazineElapsed,
		.Chamber = static_cast<u16>(Weapon.GetAmmoChamberElapsed()),
		.AmmoTypes = Weapon.AmmoType.data,
		.ChamberType = Weapon.m_ChamberAmmoType,
		.Addons = Weapon.GetAddonsState(),
		.Scope = Weapon.m_cur_scope,
		.FireMode = Magazined ? Magazined->GetFireModeIndex() : u8(0),
		.Misfire = Weapon.IsMisfire()};
}

std::optional<SurvivorItem> CaptureSurvivorItem(CInventoryItem& Item)
{
	if (Item.has_any_upgrades() || Item.object().getDestroy())
	{
		return std::nullopt;
	}

	SurvivorItem Result{.Section = Item.object().cNameSect().c_str(), .Condition = Item.GetCondition()};
	switch (Item.CurrPlace())
	{
	case eItemPlaceRuck:
		break;
	case eItemPlaceBelt:
		Result.Place = SurvivorItemPlace::Belt;
		break;
	case eItemPlaceSlot:
		Result.Place = SurvivorItemPlace::Slot;
		Result.Slot = static_cast<u8>(Item.CurrSlot());
		break;
	default:
		return std::nullopt;
	}

	if (auto* Ammo = Item.cast_weapon_ammo())
	{
		Result.State = SurvivorAmmoBox{Ammo->m_boxCurr};
	}
	else if (auto* Consumable = Item.cast_eatable_item())
	{
		Result.State = SurvivorConsumable{Consumable->GetRemainingUses()};
	}
	else if (auto* Weapon = Item.cast_weapon())
	{
		const auto State = CaptureSurvivorWeapon(*Weapon);
		if (!State)
		{
			return std::nullopt;
		}
		Result.State = *State;
	}
	return Result;
}

int SurvivorAmmoClassCount(const char* Section, const char* Key)
{
	const char* Classes = READ_IF_EXISTS(pSettings, r_string, Section, Key, nullptr);
	if (!Classes || !*Classes)
	{
		return 0;
	}

	// Weapon loading skips missing ammo sections. Reject a mismatched content
	// profile rather than letting an index select a different cartridge.
	const int Count = _GetItemCount(Classes);
	for (int Index = 0; Index < Count; ++Index)
	{
		string128 AmmoSection;
		_GetItem(Classes, Index, AmmoSection);
		if (!pSettings->section_exist(AmmoSection))
		{
			return 0;
		}
	}
	return Count;
}

bool PrepareSurvivorWeapon(CSE_ALifeItemWeapon& Record, const char* Section, const SurvivorWeapon& State)
{
	const int AmmoCount = SurvivorAmmoClassCount(Section, "ammo_class");
	const u8 MagazineType = State.AmmoTypes & 0x0f;
	const u8 GrenadeType = State.AmmoTypes >> 4;
	const bool Wgl = Record.cast_item_weapon_magazined_wgl() != nullptr;
	const bool Chambered = READ_IF_EXISTS(pSettings, r_bool, Section, "ammo_in_chamber", false);
	shared_str CapacityKey;
	CapacityKey.printf("ammo_mag_size_for_type_%d", int(MagazineType));
	const u32 Capacity = READ_IF_EXISTS(pSettings, r_u32, Section, *CapacityKey, Record.get_ammo_magsize());
	if (MagazineType >= AmmoCount || State.Magazine > Capacity ||
		State.Chamber > (Chambered ? 1 : 0) || (Chambered && State.ChamberType >= AmmoCount) ||
		(Wgl ? GrenadeType >= SurvivorAmmoClassCount(Section, "grenade_class") : GrenadeType != 0) ||
		(State.Addons & ~(CSE_ALifeItemWeapon::eWeaponAddonScope | CSE_ALifeItemWeapon::eWeaponAddonGrenadeLauncher |
			CSE_ALifeItemWeapon::eWeaponAddonSilencer)))
	{
		return false;
	}

	Record.a_elapsed.MagazineElapsed = State.Magazine;
	Record.a_ammo_type.data = State.AmmoTypes;
	Record.a_chamber_elapsed = State.Chamber;
	Record.chamber_ammo_type = State.ChamberType;
	Record.m_addon_flags.assign(State.Addons);
	Record.cur_scope = State.Scope;
	Record.misfire = State.Misfire;
	Record.wpn_state = CHUDState::eHidden;
	return true;
}

bool PrepareSurvivorItemRecord(CSE_Abstract& Record, const SurvivorItem& State)
{
	auto* InventoryItem = Record.cast_inventory_item();
	if (!InventoryItem || !InventoryItem->m_upgrades.empty())
	{
		return false;
	}

	InventoryItem->m_fCondition = State.Condition;
	if (auto* Ammo = Record.cast_item_ammo())
	{
		const auto* AmmoState = std::get_if<SurvivorAmmoBox>(&State.State);
		if (!AmmoState || AmmoState->Rounds > Ammo->m_boxSize)
		{
			return false;
		}
		Ammo->a_elapsed = AmmoState->Rounds;
		return true;
	}
	if (auto* Weapon = Record.cast_item_weapon())
	{
		const auto* WeaponState = std::get_if<SurvivorWeapon>(&State.State);
		return WeaponState && PrepareSurvivorWeapon(*Weapon, State.Section.c_str(), *WeaponState);
	}
	return std::holds_alternative<std::monostate>(State.State) || std::holds_alternative<SurvivorConsumable>(State.State);
}

bool PrepareSurvivorItemForAttach(CInventory& Inventory, CInventoryItem& Item, const SurvivorItem& State)
{
	if (const auto* Consumable = std::get_if<SurvivorConsumable>(&State.State))
	{
		auto* Live = Item.cast_eatable_item();
		if (!Live || Consumable->Uses > Live->GetMaxUses())
		{
			return false;
		}
		Live->SetRemainingUses(Consumable->Uses);
	}
	if (const auto* Weapon = std::get_if<SurvivorWeapon>(&State.State))
	{
		auto* Live = Item.cast_weapon();
		auto* Magazined = Live ? Live->cast_weapon_magazined() : nullptr;
		if (!Live || (Magazined ? !Magazined->SetFireModeIndex(Weapon->FireMode) : Weapon->FireMode != 0))
		{
			return false;
		}
	}

	Item.SetCondition(State.Condition);
	switch (State.Place)
	{
	case SurvivorItemPlace::Slot:
		if (!Inventory.CanPutInSlot(&Item, State.Slot))
		{
			return false;
		}
		Item.m_ItemCurrPlace.type = eItemPlaceSlot;
		Item.m_ItemCurrPlace.slot_id = State.Slot;
		break;
	case SurvivorItemPlace::Belt:
		if (!Inventory.CanPutInBelt(&Item))
		{
			return false;
		}
		Item.m_ItemCurrPlace.type = eItemPlaceBelt;
		break;
	case SurvivorItemPlace::Ruck:
		Item.m_ItemCurrPlace.type = eItemPlaceRuck;
		break;
	}
	return true;
}
}

CActor* xrServer::FindWorkerSurvivor(Multiplayer::WorkerCombatant Actor, CSE_ALifeCreatureActor*& Record)
{
	auto* Entity = ID_to_entity(Actor.Id);
	if (!StandaloneMapWorker || !Entity || Entity->owner || Entity->ID_Parent != u16(-1) ||
		WorkerRole(*Entity) != Multiplayer::WorkerObjectRole::Survivor || WorkerCombatantAt(Actor.Id, u64(-1)) != Actor)
	{
		return nullptr;
	}

	Record = smart_cast<CSE_ALifeCreatureActor*>(Entity);
	auto* Object = Level().Objects.net_Find(Actor.Id);
	auto* Body = Object ? Object->cast_actor() : nullptr;
	return Record && Record->m_holderID == u16(-1) && Body && Body->IsWorkerOwned() && Body->Local() &&
		!Body->getDestroy() ? Body : nullptr;
}

CActor* xrServer::FindLiveWorkerSurvivor(Multiplayer::WorkerCombatant Actor, CSE_ALifeCreatureActor*& Record)
{
	auto* Body = FindWorkerSurvivor(Actor, Record);
	return Body && Body->g_Alive() ? Body : nullptr;
}

std::optional<Multiplayer::SurvivorSnapshotBytes> xrServer::CaptureWorkerSurvivor(Multiplayer::WorkerCombatant Actor)
{
	using namespace Multiplayer;
	CSE_ALifeCreatureActor* Record = nullptr;
	auto* Body = FindLiveWorkerSurvivor(Actor, Record);
	if (!Body)
	{
		return std::nullopt;
	}

	const auto& Inventory = Body->inventory();
	if (Inventory.m_all.size() > SurvivorSnapshotMaxItems || Inventory.m_all.size() != Record->children.size() ||
		Inventory.GetActiveSlot() > SurvivorSnapshotMaxSlot ||
		(Inventory.GetActiveSlot() != NO_ACTIVE_SLOT && (!Inventory.ActiveItem() || !Inventory.ActiveItem()->cast_hud_item())))
	{
		return std::nullopt;
	}

	const auto& Position = Body->Position();
	const auto Orientation = Body->Orientation();
	SurvivorSnapshot Snapshot{.Health = Body->GetfHealth(), .Money = Body->get_money(),
		.ActiveSlot = static_cast<u8>(Inventory.GetActiveSlot()),
		.Pose = SurvivorPose{Position.x, Position.y, Position.z, Orientation.yaw, Orientation.pitch, Orientation.roll},
		.Satiety = Body->conditions().GetSatiety()};
	Snapshot.Items.reserve(Inventory.m_all.size());
	for (auto* Item : Inventory.m_all)
	{
		const u16 Id = Item->object_id();
		const auto* ItemRecord = ID_to_entity(Id);
		if (!ItemRecord || ItemRecord->owner || ItemRecord->ID_Parent != Actor.Id || !ItemRecord->children.empty() ||
			Item->object().H_Parent() != Body || std::ranges::find(Record->children, Id) == Record->children.end())
		{
			return std::nullopt;
		}
		auto State = CaptureSurvivorItem(*Item);
		if (!State)
		{
			return std::nullopt;
		}
		Snapshot.Items.push_back(std::move(*State));
	}

	std::ranges::stable_sort(Snapshot.Items, {}, SurvivorPlacementOrder);
	return EncodeSurvivorSnapshot(Snapshot);
}

bool xrServer::RestoreWorkerSurvivor(Multiplayer::WorkerCombatant Actor, xr_span<const u8> Bytes)
{
	using namespace Multiplayer;
	CSE_ALifeCreatureActor* Record = nullptr;
	auto* Body = FindLiveWorkerSurvivor(Actor, Record);
	auto Snapshot = DecodeSurvivorSnapshot(Bytes);
	if (!Snapshot || !Body || !Body->inventory().m_all.empty() || !Record->children.empty() ||
		Body->inventory().GetActiveSlot() != NO_ACTIVE_SLOT || Body->inventory().GetNextActiveSlot() != NO_ACTIVE_SLOT ||
		(Body->InfinitiveMoney() && Body->get_money() > Snapshot->Money))
	{
		return false;
	}

	auto& Inventory = Body->inventory();
	std::ranges::stable_sort(Snapshot->Items, {}, SurvivorPlacementOrder);
	xr_vector<SurvivorItemRecord> Records;
	Records.reserve(Snapshot->Items.size());
	for (const auto& State : Snapshot->Items)
	{
		if (State.Slot > Inventory.LastSlot() || !pSettings->line_exist(State.Section.c_str(), "class"))
		{
			return false;
		}
		SurvivorItemRecord Item(entity_Create(State.Section.c_str()));
		if (!Item || !PrepareSurvivorItemRecord(*Item, State))
		{
			return false;
		}
		Item->m_gameType.m_GameType.assign(static_cast<u16>(game->Type()));
		Item->o_Position = Body->Position();
		Records.push_back(std::move(Item));
	}

	auto& Map = Level();
	xr_vector<u16> Created;
	Created.reserve(Records.size());
	xr_scope_exit Rollback([&] {
		if (Created.empty())
		{
			return;
		}
		for (u16 Id : Created)
		{
			auto* Item = ID_to_entity(Id);
			if (Item->ID_Parent == Actor.Id)
			{
				Perform_reject(Item, Record, 0);
			}
			Perform_destroy(Item, net_flags(true, true));
		}
		CHECK_OR_EXIT(ReconcileWorkerObjects(), "Failed to clean up a rejected survivor snapshot");
		Inventory.SetActiveSlot(NO_ACTIVE_SLOT);
	});

	for (std::size_t Index = 0; Index < Records.size(); ++Index)
	{
		auto& Item = *Records[Index];
		const auto& State = Snapshot->Items[Index];
		if (!RegisterWorkerRecord(Item, false))
		{
			return false;
		}
		Records[Index].release();
		Created.push_back(Item.ID);
		if (!Map.SpawnAuthoritativeObject(Item))
		{
			return false;
		}
		auto* Object = Map.Objects.net_Find(Item.ID);
		auto* LiveItem = Object ? Object->cast_inventory_item() : nullptr;
		if (!LiveItem || !PrepareSurvivorItemForAttach(Inventory, *LiveItem, State) ||
			!LinkWorkerChild(*Record, Item))
		{
			return false;
		}
	}

	// Attaching later items can move items that previously occupied a slot.
	for (std::size_t Index = 0; Index < Created.size(); ++Index)
	{
		auto* Object = Map.Objects.net_Find(Created[Index]);
		auto* Live = Object ? Object->cast_inventory_item() : nullptr;
		if (!Live || Object->H_Parent() != Body || CaptureSurvivorItem(*Live) != Snapshot->Items[Index])
		{
			return false;
		}
	}

	if (Snapshot->Health > Body->conditions().GetMaxHealth())
	{
		return false;
	}
	if (Snapshot->ActiveSlot != NO_ACTIVE_SLOT)
	{
		auto* Active = Inventory.ItemFromSlot(Snapshot->ActiveSlot);
		if (!Active || !Active->cast_hud_item())
		{
			return false;
		}
	}

	Inventory.SetActiveSlot(Snapshot->ActiveSlot);
	Body->SetfHealth(Snapshot->Health);
	Body->conditions().SetActorSatiety(Snapshot->Satiety);
	Record->set_health(Body->GetfHealth());
	Body->set_money(Snapshot->Money, false);
	Record->m_dwMoney = Body->get_money();
	Rollback.release();
	return true;
}
