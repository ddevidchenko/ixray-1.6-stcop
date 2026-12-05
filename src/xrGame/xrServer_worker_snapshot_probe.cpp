#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Actor.h"
#include "Inventory.h"
#include "Weapon.h"
#include "WeaponAmmo.h"
#include "xrServer_Objects_ALife_Monsters.h"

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
		Invalid[4] = 2; // An unsupported snapshot version.
		const float Health = Target->GetfHealth();
		const u32 Money = Target->get_money();
		if (RestoreWorkerSurvivor(*TargetLife, Invalid) || !Target->inventory().m_all.empty() ||
			Target->GetfHealth() != Health || Target->get_money() != Money)
		{
			return false;
		}
		auto InvalidItem = DecodeSurvivorSnapshot(Probe.Bytes);
		if (!InvalidItem || InvalidItem->Items.empty())
		{
			return false;
		}
		InvalidItem->Items.back().Section = "coop_snapshot_unknown_section";
		const auto BadItems = EncodeSurvivorSnapshot(*InvalidItem);
		if (!BadItems || RestoreWorkerSurvivor(*TargetLife, *BadItems) || !Target->inventory().m_all.empty() ||
			Target->GetfHealth() != Health || Target->get_money() != Money)
		{
			return false;
		}

		if (!RestoreWorkerSurvivor(*TargetLife, Probe.Bytes) || CaptureWorkerSurvivor(*TargetLife) != Probe.Bytes ||
			RestoreWorkerSurvivor(*TargetLife, Probe.Bytes))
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
	}
	if (!FirstAmmo || !SecondAmmo || !Equipped || !RemoveWorkerActor(*SourceLife))
	{
		return false;
	}
	Probe.Bytes = *Bytes;
	Trace("captured");
	Probe.Phase = Restore;
	return true;
}
