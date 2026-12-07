#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "GameObject.h"
#include "InventoryBox.h"
#include "CharacterPhysicsSupport.h"
#include "Inventory.h"
#include "PHMovementControl.h"
#include "sound_player.h"
#include "WeaponMagazined.h"
#include "Multiplayer/WorkerObjectPlan.h"
#include "Multiplayer/WorkerAnomalyRegistration.h"
#include "xrServer_Objects_ALife_All.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/telekinesis.h"
#include "ai/monsters/telekinetic_object.h"
#include "agent_manager.h"
#include "agent_enemy_manager.h"
#include "dynamic_obstacles_avoider.h"
#include "moving_objects.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai_space.h"
#include "../xrEngine/Engine.h"

#include <algorithm>
#include <limits>

namespace
{
CGameObject* LiveWorkerGameObject(CObject* Object)
{
	auto* GameObject = Object ? Object->cast_game_object() : nullptr;
	return GameObject && GameObject->Local() && GameObject->Ready() && !GameObject->getDestroy() && !GameObject->object_removed() ?
		GameObject : nullptr;
}

const CInifile* WorkerAnomalyIni(CGameObject& Object)
{
	const auto* Ini = Object.spawn_ini();
	return Ini && Ini->section_exist("anomal_zone") ? Ini : nullptr;
}
}

bool xrServer::ReconcileWorkerObjects(bool Unloading)
{
	using namespace Multiplayer;
	auto& Map = Level();
	auto& Objects = Map.Objects;
	Objects.FlushDestroyedObjects();

	xr_vector<WorkerObjectLink> Live;
	Live.reserve(Objects.o_count());
	for (u32 Index = 0; Index < Objects.o_count(); ++Index)
	{
		auto* Object = Objects.o_get_by_iterator(Index);
		const auto* Parent = Object->H_Parent();
		Live.push_back({Object->ID(), Parent ? Parent->ID() : LiveObjects::InvalidId});
	}

	xr_vector<WorkerObjectLink> Registry;
	if (!Unloading)
	{
		Registry.reserve(entities.size());
		for (const auto& [Id, Entity] : entities)
		{
			if (!Entity || Id != Entity->ID || Entity->owner)
			{
				Msg("! Invalid standalone map registry record for id=%u", unsigned(Id));
				return false;
			}
			if (WorkerRole(*Entity) != WorkerObjectRole::Ignored)
			{
				Registry.push_back({Id, Entity->ID_Parent});
			}
		}
	}

	xr_vector<u16> Retired;
	Retired.swap(RetiredWorkerIds);
	const auto Plan = PlanWorkerObjects(Live, Registry, Retired);
	if (!Plan)
	{
		Msg("! Invalid parent hierarchy in the standalone map worker");
		return false;
	}
	bool AnomalyObjectsSpawned = false;
	for (const auto& Change : *Plan)
	{
		bool Applied = false;
		switch (Change.Action)
		{
		case WorkerObjectAction::Detach:
			Applied = Map.DetachAuthoritativeObject(Change.Id);
			break;
		case WorkerObjectAction::Remove:
			Applied = Map.RemoveAuthoritativeObject(Change.Id);
			Objects.FlushDestroyedObjects();
			break;
		case WorkerObjectAction::Spawn:
			if (auto* Entity = ID_to_entity(Change.Id))
			{
				Applied = Map.SpawnAuthoritativeObject(*Entity, WorkerRole(*Entity) == WorkerObjectRole::Survivor);
				if (Applied && !AnomalyObjectsSpawned)
				{
					auto* Object = LiveWorkerGameObject(Objects.net_Find(Change.Id));
					AnomalyObjectsSpawned = Object && (Object->cast_anomaly_zone() || WorkerAnomalyIni(*Object));
				}
			}
			break;
		case WorkerObjectAction::Attach:
			Applied = AttachWorkerObject(Change.Id, Change.Parent);
			break;
		}
		if (!Applied)
		{
			Msg("! Standalone map worker could not apply object change action=%u id=%u",
				unsigned(Change.Action), unsigned(Change.Id));
			return false;
		}
	}
	if (AnomalyObjectsSpawned)
	{
		RegisterWorkerAnomalyZones();
	}
	return true;
}

void xrServer::RegisterWorkerAnomalyZones()
{
	xr_vector<Multiplayer::WorkerObjectLifetime> Zones;
	xr_vector<shared_str> Fields;
	auto& Map = Level();
	for (u32 Index = 0; Index < Map.Objects.o_count(); ++Index)
	{
		auto* Object = LiveWorkerGameObject(Map.Objects.o_get_by_iterator(Index));
		if (!Object || Map.Objects.net_Find(Object->ID()) != Object)
		{
			continue;
		}
		const auto Life = WorkerCombatantAt(Object->ID(), u64(-1));
		if (!Life)
		{
			continue;
		}
		if (Object->cast_anomaly_zone())
		{
			Fields.push_back(Object->cName());
		}
		if (WorkerAnomalyIni(*Object))
		{
			Zones.push_back(*Life);
		}
	}
	std::ranges::sort(Zones, {}, &Multiplayer::WorkerObjectLifetime::Id);
	const auto Registered = Multiplayer::RegisterWorkerAnomalyZones(WorkerAnomalies, Zones,
		[this](auto Life) { return WorkerCombatantAt(Life.Id, u64(-1)) == Life; },
		[&](auto Life) -> std::optional<Multiplayer::WorkerAnomalyDefinition> {
			auto* Object = LiveWorkerGameObject(Map.Objects.net_Find(Life.Id));
			const auto* Ini = Object ? WorkerAnomalyIni(*Object) : nullptr;
			if (!Ini)
			{
				return std::nullopt;
			}
			auto Definition = Multiplayer::ReadWorkerAnomalyDefinition(*Ini, *pSettings, ai().patrol_paths(), Fields);
			if (!Definition)
			{
				Msg("! Map worker anomaly '%s': definition rejected (code=%u layer=%u)", Object->cName().c_str(),
					unsigned(Definition.error().Code), unsigned(Definition.error().Layer));
				return std::nullopt;
			}
			return std::move(*Definition);
		});
	if (Registered)
	{
		Msg("Map worker registered %u authored anomaly zones", unsigned(Registered));
	}
}

CAI_Stalker* xrServer::FindWorkerStalker(Multiplayer::WorkerCombatant Life) noexcept
{
	if (WorkerCombatantAt(Life.Id, u64(-1)) != Life)
	{
		return nullptr;
	}
	auto* Object = Level().Objects.net_Find(Life.Id);
	return Object ? Object->cast_stalker() : nullptr;
}

bool xrServer::CollectWorkerStalkerTurns()
{
	WorkerStalkerTurns.clear();
	const auto* Authority = WorkerTickAuthority();
	const auto Phase = Authority ? Authority->ActiveTickPhase() : std::nullopt;
	if (!Phase || Phase->Phase != Multiplayer::TickPhase::Decisions)
	{
		return false;
	}

	WorkerCollectingStalkerTurns = true;
	const bool Advanced = Engine.Sheduler.UpdateFixedStep(Multiplayer::WorkerFixedTickDriver::TickMilliseconds);
	WorkerCollectingStalkerTurns = false;
	return Advanced;
}

bool xrServer::QueueWorkerStalkerTurn(u16 Id, u32 Elapsed)
{
	if (!WorkerCollectingStalkerTurns)
	{
		return false;
	}

	const auto Life = WorkerCombatantAt(Id, u64(-1));
	if (!Life)
	{
		return false;
	}
	WorkerStalkerTurns.push_back({*Life, Elapsed});
	return true;
}

void xrServer::DistributeWorkerSquadEnemies(u64 Tick)
{
	const auto* Authority = WorkerTickAuthority();
	const auto Phase = Authority ? Authority->ActiveTickPhase() : std::nullopt;
	if (Phase != Multiplayer::TickPhaseContext{Multiplayer::TickPhase::Decisions, Tick})
	{
		return;
	}

	std::ranges::sort(WorkerStalkerTurns, {}, [](const WorkerStalkerTurn& Turn) { return Turn.Life.Id; });
	const auto VisitDueStalkers = [this](const auto& Visit) {
		for (const auto& Turn : WorkerStalkerTurns)
		{
			if (auto* Stalker = FindWorkerStalker(Turn.Life); Stalker && Stalker->CanRunWorkerTick())
			{
				Visit(*Stalker);
			}
		}
	};
	Multiplayer::RunWorkerSquadEnemySelection(VisitDueStalkers,
		[](CAI_Stalker& Stalker) { Stalker.BeginWorkerEnemySelection(); },
		[Phase](CAI_Stalker& Stalker) { Stalker.agent_manager().enemy().RunWorkerDistribution(Phase); },
		[Tick](CAI_Stalker& Stalker) { Stalker.FinishWorkerEnemySelection(Tick); });
}

void xrServer::PlanWorkerStalkerTurns()
{
	for (const auto& Turn : WorkerStalkerTurns)
	{
		if (auto* Stalker = FindWorkerStalker(Turn.Life); Stalker && Stalker->CanRunWorkerTick())
		{
			Stalker->FinishWorkerStalkerTurn(Turn.Elapsed);
		}
	}
	WorkerStalkerTurns.clear();
	DecideWorkerStalkerWeapons();
}

void xrServer::DecideWorkerStalkerWeapons()
{
	auto& Objects = Level().Objects;
	WorkerStalkers.clear();
	for (u32 Index = 0; Index < Objects.o_count(); ++Index)
	{
		auto* Stalker = Objects.o_get_by_iterator(Index)->cast_stalker();
		if (Stalker && Stalker->g_Alive())
		{
			if (const auto Life = WorkerCombatantAt(Stalker->ID(), u64(-1)))
			{
				WorkerStalkers.push_back(*Life);
			}
		}
	}

	// Planner actions may change the live object list. Each phase resolves the registered lives again.
	std::ranges::sort(WorkerStalkers, {}, &Multiplayer::WorkerCombatant::Id);
	for (const auto& Life : WorkerStalkers)
	{
		if (auto* Stalker = FindWorkerStalker(Life))
		{
			Stalker->DecideWorkerWeapons();
		}
	}
}

std::optional<xrServer::WorkerStalkerEquipment> xrServer::FindWorkerStalkerEquipment(Multiplayer::WorkerCombatant Life) noexcept
{
	auto* Stalker = FindWorkerStalker(Life);
	auto* Item = Stalker && Stalker->CanRunWorkerTick() ? Stalker->inventory().ActiveItem() : nullptr;
	auto* Weapon = Item ? Item->cast_weapon_magazined() : nullptr;
	if (!Weapon || Weapon->object_removed() || !Weapon->UsesWorkerStalkerFirearm() || Life.Birth > std::numeric_limits<u32>::max())
	{
		return {};
	}
	const auto WeaponLife = WorkerCombatantAt(Weapon->ID(), u64(-1));
	if (!WeaponLife)
	{
		return {};
	}

	// A native NPC has one life per registry birth.
	const auto Birth = static_cast<u32>(Life.Birth);
	const Multiplayer::Coop::WorkerFirearmBinding Binding{{Life.Id, Birth, Birth}, WeaponLife->Id, WeaponLife->Birth};
	return WorkerStalkerEquipment{*Stalker, *Weapon, Binding};
}

void xrServer::PrepareWorkerStalkerMovement() noexcept
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}
	const bool DynamicEnabled = dynamic_obstacles_avoider::WorkerEnabled();
	xr_vector<Multiplayer::WorkerCombatant> Routes;
	(void)WorkerStalkerObstacles.Run(*Authority, WorkerStalkers,
		[&](Multiplayer::WorkerCombatant Life) {
			auto* Stalker = FindWorkerStalker(Life);
			if (!Stalker || !Stalker->StageWorkerSteering(*Authority) || !DynamicEnabled)
			{
				return false;
			}
			Routes.push_back(Life);
			return true;
		},
		[&](const auto& Report) {
			struct Route
			{
				Multiplayer::WorkerCombatant Life;
				const CAI_Stalker* Stalker;
			};
			xr_vector<Route> Ready;
			Ready.reserve(Routes.size());
			for (const auto& Life : Routes)
			{
				if (auto* Stalker = FindWorkerStalker(Life); Stalker && Stalker->CanRunWorkerTick() &&
					Stalker->movement().CanPredictWorkerRoute())
				{
					Ready.push_back({Life, Stalker});
				}
			}

			const auto& Moving = ai().moving_objects();
			for (size_t FirstIndex = 0; FirstIndex < Ready.size(); ++FirstIndex)
			{
				const auto& First = Ready[FirstIndex];
				for (size_t SecondIndex = FirstIndex + 1; SecondIndex < Ready.size(); ++SecondIndex)
				{
					const auto& Second = Ready[SecondIndex];
					if (Moving.WorkerStalkerRoutesConflict(*First.Stalker, *Second.Stalker))
					{
						(void)Report(First.Life, Second.Life);
					}
				}
			}
		},
		[&](Multiplayer::WorkerCombatant Life) {
			if (auto* Stalker = FindWorkerStalker(Life))
			{
				const auto* Decision = WorkerStalkerObstacles.Find(*Authority, Life);
				if (!Decision || Decision->Wait)
				{
					Stalker->FinishWorkerSteering(*Authority, nullptr);
					return;
				}

				obstacles_query Candidates;
				for (const auto& Candidate : Decision->Candidates)
				{
					if (const auto* Other = FindWorkerStalker(Candidate))
					{
						Candidates.add(Other);
					}
				}
				Stalker->FinishWorkerSteering(*Authority, &Candidates);
			}
		});
}

CBaseMonster* xrServer::FindWorkerMonster(Multiplayer::WorkerCombatant Life) noexcept
{
	if (WorkerCombatantAt(Life.Id, u64(-1)) != Life)
	{
		return nullptr;
	}
	auto* Object = Level().Objects.net_Find(Life.Id);
	return Object ? Object->cast_base_monster() : nullptr;
}

void xrServer::PrepareWorkerMonsterMovement() noexcept
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}
	(void)WorkerMonsterTicks.Prepare(*Authority, WorkerMonsters,
		[this](auto& Lives) {
			auto& Objects = Level().Objects;
			for (u32 Index = 0; Index < Objects.o_count(); ++Index)
			{
				auto* Monster = Objects.o_get_by_iterator(Index)->cast_base_monster();
				if (Monster && Monster->CanRunWorkerTick())
				{
					if (const auto Life = WorkerCombatantAt(Monster->ID(), u64(-1)))
					{
						Lives.push_back(*Life);
					}
				}
			}
		},
		// Monsters do not take part in the stalkers' dynamic obstacle decisions.
		[this, Authority](Multiplayer::WorkerCombatant Life) {
			if (auto* Monster = FindWorkerMonster(Life))
			{
				const bool RouteStaged = Monster->StageWorkerSteering(*Authority);
				if (WorkerMutantMeleeProbe && RouteStaged)
				{
					WorkerMutantMeleeProbe->ObserveRoute(*Authority, Life);
				}
				Monster->FinishWorkerSteering(*Authority, nullptr);
			}
		});
}

void xrServer::PublishWorkerMonsterPoses(u64 Tick) noexcept
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}
	(void)WorkerMonsterTicks.Publish(*Authority, Tick, WorkerMonsters, [this, Authority, Tick](Multiplayer::WorkerCombatant Life) {
		if (auto* Monster = FindWorkerMonster(Life))
		{
			Monster->PublishWorkerPose(Tick);
			if (WorkerMutantMeleeProbe && Monster->Visual() && Monster->CanRunWorkerTick())
			{
				const auto& Position = Monster->Position();
				WorkerMutantMeleeProbe->ObservePose(*Authority, Life, {Position.x, Position.z});
			}
		}
	});
}

void xrServer::FireWorkerMonsterEvents(u64 Tick) noexcept
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}
	(void)WorkerMonsterTicks.FireEvents(*Authority, Tick, WorkerMonsters, [this](Multiplayer::WorkerCombatant Life) {
		if (auto* Monster = FindWorkerMonster(Life))
		{
			Monster->FireWorkerAnimationEvents();
		}
	});
}

xr_vector<xrServer::WorkerLiftedWeapon> xrServer::FindWorkerLiftedWeapons() noexcept
{
	xr_vector<WorkerLiftedWeapon> Lifted;
	for (const auto& Life : WorkerMonsters)
	{
		auto* Monster = FindWorkerMonster(Life);
		auto* Holder = Monster ? smart_cast<CTelekinesis*>(Monster) : nullptr;
		if (!Holder || Life.Birth > std::numeric_limits<u32>::max())
		{
			continue;
		}

		// A native monster has one life per registry birth.
		const auto Birth = static_cast<u32>(Life.Birth);
		for (auto* Hold : Holder->get_tele_objects())
		{
			auto* Lift = Hold->cast_telekinetic_weapon_object();
			auto* Weapon = Lift ? Lift->weapon : nullptr;
			if (!Weapon || Weapon->object_removed() || !Weapon->IsLiftedBy(Life.Id))
			{
				continue;
			}
			if (const auto WeaponLife = WorkerCombatantAt(Weapon->ID(), u64(-1)))
			{
				Lifted.push_back({*Weapon, {{Life.Id, Birth, Birth}, WeaponLife->Id, WeaponLife->Birth}});
			}
		}
	}
	return Lifted;
}

void xrServer::CaptureWorkerLiftedMuzzles(u64 Tick) noexcept
{
	if (const auto* Authority = WorkerTickAuthority())
	{
		for (const auto& Lifted : FindWorkerLiftedWeapons())
		{
			Lifted.Weapon.CaptureWorkerLiftedMuzzle(*Authority, Lifted.Binding, Tick);
		}
	}
}

void xrServer::RunWorkerLiftedWeapons() noexcept
{
	if (const auto* Authority = WorkerTickAuthority())
	{
		for (const auto& Lifted : FindWorkerLiftedWeapons())
		{
			Lifted.Weapon.RunWorkerLiftedFirearm(*Authority, Lifted.Binding);
		}
	}
}

namespace
{
CCharacterPhysicsSupport* WorkerTargetPhysics(CObject& Object)
{
	auto* Target = Object.cast_entity_alive();
	if (!Target || !Target->Ready() || !Target->Local() || Target->getDestroy() ||
		Target->object_removed() || !Target->g_Alive() || Target->animation_movement_controlled())
	{
		return nullptr;
	}

	auto* Physics = Target->character_physics_support();
	return Physics && Physics->movement()->CanDriveArenaCharacter() ? Physics : nullptr;
}
}

void xrServer::CaptureWorkerTargetPositions(const Multiplayer::AuthoritativeMap& Authority, u64 Tick) noexcept
{
	(void)WorkerTargetHistory.Capture(Authority, Tick, [this](const auto& Record) {
		auto& Objects = Level().Objects;
		for (u32 Index = 0; Index < Objects.o_count(); ++Index)
		{
			auto& Object = *Objects.o_get_by_iterator(Index);
			auto* Physics = WorkerTargetPhysics(Object);
			if (!Physics)
			{
				continue;
			}

			if (const auto Life = WorkerCombatantAt(Object.ID(), u64(-1)))
			{
				Fvector Position;
				Physics->movement()->GetCharacterPosition(Position);
				(void)Record(*Life, {Position.x, Position.y, Position.z}, Physics->GetPositionRevision());
			}
		}
	});
}

std::optional<Fvector> xrServer::WorkerTargetLead(const CGameObject& Target) noexcept
{
	const auto* Authority = WorkerTickAuthority();
	auto* Object = Level().Objects.net_Find(Target.ID());
	if (!Authority || Object != &Target)
	{
		return {};
	}
	auto* Physics = WorkerTargetPhysics(*Object);
	if (!Physics)
	{
		return {};
	}

	const auto Life = WorkerCombatantAt(Target.ID(), u64(-1));
	const auto Lead = Life ? WorkerTargetHistory.Lead(*Authority, *Life, Physics->GetPositionRevision()) : std::nullopt;
	if (!Lead)
	{
		return {};
	}
	return Fvector().set((*Lead)[0], (*Lead)[1], (*Lead)[2]);
}

void xrServer::CaptureWorkerStalkerPoses(u64 Tick) noexcept
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}
	(void)WorkerStalkerSight.Run(*Authority, Tick, WorkerStalkers,
		[this](Multiplayer::WorkerCombatant Life) {
			auto* Stalker = FindWorkerStalker(Life);
			if (Stalker && Stalker->CanRunWorkerTick())
			{
				Stalker->SyncWorkerSteeringPose();
			}
		},
		[this, Authority, Tick] {
			CaptureWorkerTargetPositions(*Authority, Tick);
		},
		[this](Multiplayer::WorkerCombatant Life, const Multiplayer::WorkerStalkerSightStep& Step) {
			auto* Stalker = FindWorkerStalker(Life);
			return Stalker && Stalker->CanRunWorkerTick() && Stalker->AdvanceWorkerAnimation(Step);
		},
		[this](Multiplayer::WorkerCombatant Life, const Multiplayer::WorkerStalkerSightStep& Step) {
			auto* Stalker = FindWorkerStalker(Life);
			return Stalker && Stalker->CanRunWorkerTick() && Stalker->FinalizeWorkerPose(Step);
		},
		[this, Authority, Tick](Multiplayer::WorkerCombatant Life) {
			const auto Equipped = FindWorkerStalkerEquipment(Life);
			if (Equipped && Equipped->Shooter.character_physics_support()->movement()->CharacterExist())
			{
				Equipped->Weapon.CaptureWorkerStalkerMuzzle(*Authority, Equipped->Binding, Tick,
					Equipped->Shooter.XFORM(), Equipped->Shooter);
			}
		});
}

CCreature* xrServer::FindWorkerCreature(Multiplayer::WorkerCombatant Life) noexcept
{
	if (WorkerCombatantAt(Life.Id, u64(-1)) != Life)
	{
		return nullptr;
	}
	auto* Object = Level().Objects.net_Find(Life.Id);
	return Object ? Object->cast_creature() : nullptr;
}

void xrServer::UpdateWorkerCreatureSounds(u64 Tick) noexcept
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}
	// Corpses stay in the pass, so death cues play out after the life leaves steering.
	(void)WorkerCreatureSounds.Run(*Authority, Tick, WorkerSoundLives,
		[this](auto& Lives) {
			auto& Objects = Level().Objects;
			for (u32 Index = 0; Index < Objects.o_count(); ++Index)
			{
				auto* Creature = Objects.o_get_by_iterator(Index)->cast_creature();
				if (Creature && Creature->CanServiceWorkerSound())
				{
					if (const auto Life = WorkerCombatantAt(Creature->ID(), u64(-1)))
					{
						Lives.push_back(*Life);
					}
				}
			}
		},
		[this, Authority, Tick](Multiplayer::WorkerCombatant Life) {
			if (auto* Creature = FindWorkerCreature(Life))
			{
				Creature->UpdateWorkerSound(*Authority, Tick);
			}
		});
}

void xrServer::RunWorkerStalkerWeapons() noexcept
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}
	for (const auto& Life : WorkerStalkers)
	{
		if (const auto Equipped = FindWorkerStalkerEquipment(Life))
		{
			Equipped->Weapon.RunWorkerStalkerFirearm(*Authority, Equipped->Binding);
		}
	}
}

bool xrServer::SeedWorkerProbe()
{
	if (Encounter)
	{
		if (!std::ranges::all_of(Encounter->Spawns, [](const auto& Spawn) { return !Spawn.empty(); }))
		{
			Msg("! Combined encounter fixture is missing a named participant");
			return false;
		}
		return true;
	}
	if (strstr(Core.Params, "-coop_map_worker_anomaly_damage_probe"))
	{
		return SeedWorkerAnomalyDamageProbe();
	}
	if (strstr(Core.Params, "-coop_map_worker_grenade_probe"))
	{
		return SeedWorkerGrenadeProbe();
	}
	if (strstr(Core.Params, "-coop_map_worker_mutant_melee_probe"))
	{
		return SeedWorkerMutantMeleeProbe();
	}
	if (strstr(Core.Params, "-coop_map_worker_snapshot_probe"))
	{
		WorkerSnapshotProbe.Phase = SnapshotProbePhase::QueueItems;
		return SeedWorkerActorProbe();
	}
	if (strstr(Core.Params, "-coop_map_worker_actor_probe"))
	{
		return SeedWorkerActorProbe();
	}
	if (strstr(Core.Params, "-coop_map_worker_stalker_probe"))
	{
		return SeedWorkerCombatProbe(true);
	}
	if (strstr(Core.Params, "-coop_map_worker_combat_probe"))
	{
		return SeedWorkerCombatProbe(false);
	}
	WorkerProbe.LocalEvents = strstr(Core.Params, "-coop_map_worker_event_probe") != nullptr;
	if (!WorkerProbe.LocalEvents && !strstr(Core.Params, "-coop_map_worker_probe"))
	{
		return true;
	}

	Fvector Position;
	Level().ObjectSpace.GetBoundingVolume().getcenter(Position);
	const auto Register = [&](const char* Section, u16 Parent) -> CSE_Abstract* {
		if (!pSettings->line_exist(Section, "class"))
		{
			return nullptr;
		}
		auto* Record = entity_Create(Section);
		if (!Record)
		{
			return nullptr;
		}
		Record->m_gameType.m_GameType.assign(eGameIDDeathmatch);
		Record->ID_Parent = Parent;
		Record->o_Position = Position;
		NET_Packet Spawn;
		Record->Spawn_Write(Spawn, false);
		F_entity_Destroy(Record);
		u16 Message;
		Spawn.r_begin(Message);
		if (Message != M_SPAWN)
		{
			return nullptr;
		}
		ClientID Source;
		Source.set(0); // Match authored level spawns, which have no owning client.
		return Process_spawn(Spawn, Source);
	};

	auto* Box = Register("inventory_box", Multiplayer::LiveObjects::InvalidId);
	if (!Box || !smart_cast<CSE_ALifeInventoryBox*>(Box))
	{
		Msg("! Standalone map worker fixture is missing inventory_box");
		return false;
	}
	auto* Item = Register("bandage", Box->ID);
	if (!Item || !Item->cast_inventory_item())
	{
		Msg("! Standalone map worker fixture is missing bandage");
		return false;
	}

	WorkerProbe.Box = Box->ID;
	WorkerProbe.Item = Item->ID;
	WorkerProbe.Phase = WorkerProbePhase::Initial;
	return true;
}

bool xrServer::PrepareWorkerProbeTick()
{
	if (Encounter && !AdvanceWorkerEncounterBoundary())
	{
		return false;
	}
	if (WorkerProbe.Phase != WorkerProbePhase::Physics || physics_world()->StepsNum() <= WorkerProbe.FirstPhysicsStep)
	{
		return true;
	}

	auto* Record = ID_to_entity(WorkerProbe.Box);
	if (!Record)
	{
		return false;
	}
	Perform_destroy(Record, net_flags(true, true));
	WorkerProbe.Phase = WorkerProbePhase::Removal;
	return true;
}

bool xrServer::TickWorkerProbe(u64 CompletedTick)
{
	const bool ProbeSnapshot = WorkerSnapshotProbe.Phase != SnapshotProbePhase::Inactive;
	const bool ProbeActors = WorkerActorProbe.Phase != ActorProbePhase::Inactive;
	// The probes that enqueue events observe the results after a committed tick.
	if (LastWorkerProbeTick == CompletedTick)
	{
		return true;
	}
	LastWorkerProbeTick = CompletedTick;
	if (ProbeSnapshot)
	{
		return TickWorkerSnapshotProbe();
	}
	if (ProbeActors)
	{
		return TickWorkerActorProbe();
	}
	if (WorkerCombatProbe.Phase != CombatProbePhase::Inactive)
	{
		return TickWorkerCombatProbe();
	}
	if (WorkerProbe.Phase == WorkerProbePhase::Inactive || WorkerProbe.Phase == WorkerProbePhase::Complete)
	{
		return true;
	}

	++WorkerProbe.Tick;
	if (WorkerProbe.LocalEvents)
	{
		return TickWorkerEventProbe();
	}
	const auto Steps = physics_world()->StepsNum();
	const auto Trace = [&](const char* Phase) {
		Msg("COOP-003 native worker: map=%s phase=%s tick=%u steps=%llu clients=%u",
			PreparedMapDescription.map_name, Phase, WorkerProbe.Tick, static_cast<unsigned long long>(Steps), GetClientsCount());
	};

	auto& Objects = Level().Objects;
	switch (WorkerProbe.Phase)
	{
	case WorkerProbePhase::Initial:
	{
		auto* ItemRecord = ID_to_entity(WorkerProbe.Item);
		auto* ItemObject = Objects.net_Find(WorkerProbe.Item);
		auto* BoxObject = Objects.net_Find(WorkerProbe.Box);
		auto* Box = BoxObject ? BoxObject->cast_inventory_box() : nullptr;
		if (!ItemRecord || ItemRecord->ID_Parent != WorkerProbe.Box || !Box || Box->IsEmpty() ||
			!ItemObject || ItemObject->H_Parent() != BoxObject)
		{
			return false;
		}
		WorkerProbe.FirstPhysicsStep = Steps;
		Trace("attached");
		WorkerProbe.Phase = WorkerProbePhase::Physics;
		break;
	}
	case WorkerProbePhase::Removal:
		if (ID_to_entity(WorkerProbe.Box) || ID_to_entity(WorkerProbe.Item) ||
			Objects.net_Find(WorkerProbe.Box) || Objects.net_Find(WorkerProbe.Item))
		{
			return false;
		}
		Trace("removed");
		WorkerProbe.Phase = WorkerProbePhase::Continued;
		break;
	case WorkerProbePhase::Continued:
		Trace("running");
		WorkerProbe.Phase = WorkerProbePhase::Complete;
		break;
	default:
		break;
	}
	return true;
}

