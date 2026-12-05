#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Actor.h"
#include "Inventory.h"
#include "Weapon.h"
#include "WeaponAmmo.h"
#include "eatable_item.h"
#include "ai_space.h"
#include "level_graph.h"
#include "xrServer_Objects_ALife_Monsters.h"

bool xrServer::MutateWorkerTransferProbe(Multiplayer::WorkerCombatant Actor)
{
	CSE_ALifeCreatureActor* Record = nullptr;
	auto* Body = FindLiveWorkerSurvivor(Actor, Record);
	if (!Body || Body->GetfHealth() != .875f || Body->get_money() != 11603 || Body->inventory().m_all.size() != 3)
	{
		return false;
	}

	u32 Boxes = 0;
	for (auto* Item : Body->inventory().m_all)
	{
		auto* Ammo = Item->cast_weapon_ammo();
		if (!Ammo)
		{
			continue;
		}
		if (Ammo->m_boxCurr == 3)
		{
			Ammo->m_boxCurr = 7;
		}
		else if (Ammo->m_boxCurr == 5)
		{
			Ammo->m_boxCurr = 13;
		}
		else
		{
			return false;
		}
		++Boxes;
	}
	if (Boxes != 2)
	{
		return false;
	}
	Body->SetfHealth(.625f);
	Record->set_health(Body->GetfHealth());
	Body->set_money(19023, false);
	Record->m_dwMoney = Body->get_money();
	if (strstr(Core.Params, "-coop_map_worker_pose_probe"))
	{
		const auto* Grid = ai().get_level_graph();
		if (!Grid || !Grid->valid_vertex_id(0))
		{
			return false;
		}
		const Fvector Start = Grid->vertex_position(u32(0));
		u32 Node = 1;
		while (Grid->valid_vertex_id(Node) && Start.distance_to_sqr(Grid->vertex_position(Node)) < 9.f)
		{
			++Node;
		}
		if (!Grid->valid_vertex_id(Node))
		{
			Msg("! Native pose probe needs walk nodes at least three metres apart");
			return false;
		}
		Fmatrix Transform;
		Transform.rotateY(-.75f);
		Transform.c = Grid->vertex_position(Node);
		Transform.c.y += .03f;
		Body->ForceTransform(Transform);
		Body->Orientation() = SRotation(.75f, -.25f, .125f);
		return Start.distance_to_sqr(Body->Position()) > 6.25f;
	}
	return true;
}

bool xrServer::TickWorkerSnapshotProbe()
{
	using namespace Multiplayer;
	using enum SnapshotProbePhase;
	auto& Probe = WorkerSnapshotProbe;
	if (Probe.Phase == Complete)
	{
		return true;
	}

	auto& Map = Level();
	++Probe.Tick;
	const auto Trace = [&](const char* Phase) {
		Msg("COOP-003 survivor snapshot: map=%s phase=%s tick=%u clients=%u",
			PreparedMapDescription.map_name, Phase, Probe.Tick, GetClientsCount());
		xrLogger::FlushLog();
	};
	const auto ActorAt = [&](u32 Side) -> CActor* {
		auto* Object = Map.Objects.net_Find(WorkerActorProbe.Bodies[Side]);
		auto* Actor = Object ? Object->cast_actor() : nullptr;
		return Actor && Actor->IsWorkerOwned() && Actor->Local() && Actor->g_Alive() ? Actor : nullptr;
	};

	auto* Target = ActorAt(1);
	const auto TargetLife = WorkerCombatantAt(WorkerActorProbe.Bodies[1], u64(-1));
	if (!Target || !TargetLife || Map.game || GetClientsCount())
	{
		return false;
	}
	if (Probe.Phase == Verify)
	{
		const auto Expected = DecodeSurvivorSnapshot(Probe.Bytes);
		auto Current = CaptureWorkerSurvivor(*TargetLife);
		auto Actual = Current ? DecodeSurvivorSnapshot(*Current) : std::nullopt;
		if (!Expected || !Actual || !fsimilar(Expected->Health, Actual->Health, .02f))
		{
			return false;
		}
		// The condition scheduler can advance health between these two captures.
		Actual->Health = Expected->Health;
		// This probe restores into an actor at its own position.
		Actual->Pose = Expected->Pose;
		if (*Actual != *Expected)
		{
			return false;
		}
		Trace("checked");
		Probe.Phase = Complete;
		return true;
	}
	if (!Target->inventory().m_all.empty())
	{
		return false;
	}
	if (Probe.Phase == Restore)
	{
		if (ActorAt(0) || ID_to_entity(WorkerActorProbe.Bodies[0]))
		{
			return false;
		}
		for (u16 Id : Probe.OriginalItems)
		{
			if (Map.Objects.net_Find(Id) || ID_to_entity(Id))
			{
				return false;
			}
		}

		auto Invalid = Probe.Bytes;
		Invalid[4] = static_cast<u8>(SurvivorSnapshotVersion + 1);
		const float Health = Target->GetfHealth();
		const u32 Money = Target->get_money();
		const auto BeforeBytes = CaptureWorkerSurvivor(*TargetLife);
		const auto Before = BeforeBytes ? DecodeSurvivorSnapshot(*BeforeBytes) : std::nullopt;
		if (!Before || !Before->Pose)
		{
			return false;
		}
		const u32 RegistryCount = GetEntitiesNum();
		const u32 LiveCount = Map.Objects.o_count();
		const auto RejectedWithoutMutation = [&](xr_span<const u8> Payload) {
			return !RestoreWorkerSurvivor(*TargetLife, Payload) && Target->inventory().m_all.empty() &&
				Target->GetfHealth() == Health && Target->get_money() == Money &&
				GetEntitiesNum() == RegistryCount && Map.Objects.o_count() == LiveCount;
		};
		if (!RejectedWithoutMutation(Invalid))
		{
			return false;
		}
		auto InvalidItem = DecodeSurvivorSnapshot(Probe.Bytes);
		if (!InvalidItem || InvalidItem->Items.empty())
		{
			return false;
		}
		const auto Medkit = std::ranges::find(InvalidItem->Items, "medkit", &SurvivorItem::Section);
		if (Medkit == InvalidItem->Items.end())
		{
			return false;
		}
		Medkit->State = std::monostate{}; // Valid wire data, but the live medkit must have a use count.
		const auto WrongPayload = EncodeSurvivorSnapshot(*InvalidItem);
		Medkit->Section = "coop_snapshot_unknown_section";
		const auto BadItems = EncodeSurvivorSnapshot(*InvalidItem);
		if (!BadItems || !RejectedWithoutMutation(*BadItems) || !WrongPayload || !RejectedWithoutMutation(*WrongPayload))
		{
			return false;
		}

		auto* TargetRecord = smart_cast<CSE_ALifeCreatureActor*>(ID_to_entity(TargetLife->Id));
		if (!TargetRecord || !RestoreWorkerSurvivor(*TargetLife, Probe.Bytes) ||
			TargetRecord->get_health() != Target->GetfHealth() || TargetRecord->m_dwMoney != Target->get_money() ||
			RestoreWorkerSurvivor(*TargetLife, Probe.Bytes))
		{
			return false;
		}
		const auto Current = CaptureWorkerSurvivor(*TargetLife);
		auto Expected = DecodeSurvivorSnapshot(Probe.Bytes);
		const auto Actual = Current ? DecodeSurvivorSnapshot(*Current) : std::nullopt;
		if (!Expected || !Actual)
		{
			return false;
		}
		Expected->Pose = Before->Pose;
		if (*Expected != *Actual)
		{
			return false;
		}
		Trace("restored");
		Probe.Phase = Verify;
		return true;
	}

	auto* Source = ActorAt(0);
	const auto SourceLife = WorkerCombatantAt(WorkerActorProbe.Bodies[0], u64(-1));
	if (!Source || !SourceLife)
	{
		return false;
	}
	constexpr u32 Money = 19023;
	if (Probe.Phase == QueueItems)
	{
		for (const char* Section : {"ammo_9x18_fmj", "ammo_9x18_fmj", "medkit", "wpn_pm"})
		{
			if (!pSettings->line_exist(Section, "class"))
			{
				return false;
			}
			Map.SpawnItem(Section, Source->Position(), u32(-1), Source->ID());
		}
		Probe.Phase = Prepare;
		return true;
	}
	if (Probe.Phase == Prepare)
	{
		auto& Inventory = Source->inventory();
		if (Inventory.m_all.size() != 4)
		{
			return false;
		}
		u16 Rounds = 7;
		CWeapon* Pistol = nullptr;
		for (auto* Item : Inventory.m_all)
		{
			Probe.OriginalItems.push_back(Item->object_id());
			if (auto* Ammo = Item->cast_weapon_ammo())
			{
				Ammo->m_boxCurr = Rounds;
				Item->SetCondition(.75f);
				Rounds += 6;
			}
			else if (auto* Weapon = Item->cast_weapon())
			{
				Pistol = Weapon;
				Weapon->SetAmmoElapsed(5);
				Weapon->SetCondition(.625f);
			}
			else if (auto* Consumable = Item->cast_eatable_item())
			{
				Consumable->SetRemainingUses(1);
				Item->SetCondition(.875f);
			}
		}
		if (!Pistol || Rounds != 19)
		{
			return false;
		}
		if (Pistol->CurrPlace() != eItemPlaceSlot && !Inventory.Slot(Pistol->BaseSlot(), Pistol, true))
		{
			return false;
		}
		Inventory.SetActiveSlot(Pistol->CurrSlot());
		Source->SetfHealth(.625f);
		Source->set_money(Money, false);
		Trace("ready");
		Probe.Phase = Capture;
		return true;
	}

	const auto Bytes = CaptureWorkerSurvivor(*SourceLife);
	if (!Bytes)
	{
		Trace("missing");
		Probe.Phase = Complete;
		return true;
	}
	const auto Captured = DecodeSurvivorSnapshot(*Bytes);
	if (!Captured || Captured->Health != Source->GetfHealth() || Captured->Money != Money ||
		Captured->Items.size() != Probe.OriginalItems.size() || Captured->ActiveSlot != Source->inventory().GetActiveSlot())
	{
		return false;
	}
	bool FirstAmmo = false;
	bool SecondAmmo = false;
	bool Equipped = false;
	bool Medkit = false;
	for (const auto& Item : Captured->Items)
	{
		if (const auto* Ammo = std::get_if<SurvivorAmmoBox>(&Item.State))
		{
			FirstAmmo |= Ammo->Rounds == 7 && Item.Condition == .75f;
			SecondAmmo |= Ammo->Rounds == 13 && Item.Condition == .75f;
		}
		if (const auto* Weapon = std::get_if<SurvivorWeapon>(&Item.State))
		{
			Equipped |= Item.Section == "wpn_pm" && Weapon->Magazine == 5 && Item.Condition == .625f &&
				Item.Place == SurvivorItemPlace::Slot && Item.Slot == Captured->ActiveSlot;
		}
		if (const auto* Consumable = std::get_if<SurvivorConsumable>(&Item.State))
		{
			Medkit |= Item.Section == "medkit" && Consumable->Uses == 1 && Item.Condition == .875f;
		}
	}
	if (!FirstAmmo || !SecondAmmo || !Equipped || !Medkit || !RemoveWorkerActor(*SourceLife))
	{
		return false;
	}
	Probe.Bytes = *Bytes;
	Trace("captured");
	Probe.Phase = Restore;
	return true;
}
