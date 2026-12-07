#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Entity.h"
#include "entity_alive.h"
#include "Actor.h"
#include "AnomalyZone.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "Multiplayer/WorkerEmissionImpact.h"
#include "Hit.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../Include/xrRender/Kinematics.h"

#include <algorithm>

namespace
{
bool CanApplyWorkerDamage(CEntity* Body)
{
	if (!Body || !Body->CanFinalizeWorkerDeath())
	{
		return false;
	}
	const auto* Actor = Body->cast_actor();
	return !Actor || Actor->IsWorkerOwned();
}
}

std::optional<Multiplayer::WorkerCombatant> xrServer::WorkerCombatantAt(u16 Id, u64 Watermark)
{
	xrCriticalSectionGuard Guard(WorkerEventLock);
	const u64 Birth = WorkerEvents.Birth(Id, Watermark);
	if (!Birth)
	{
		return std::nullopt;
	}
	return Multiplayer::WorkerCombatant{Id, Birth};
}

bool xrServer::QueueWorkerEmissionImpact()
{
	using namespace Multiplayer;
	xr_vector<WorkerCombatant> Residents;
	for (const auto& [Id, Entity] : entities)
	{
		const auto* Creature = Entity ? Entity->cast_creature_abstract() : nullptr;
		if (!Creature || !Creature->g_Alive())
		{
			continue;
		}
		if (const auto Life = WorkerCombatantAt(Id, u64(-1)))
		{
			Residents.push_back(*Life);
		}
	}
	std::ranges::sort(Residents, {}, &WorkerCombatant::Id);

	auto& Map = Level();
	return QueueWorkerEmissionDamage(Residents, [&Map](WorkerCombatant Life) -> std::optional<Fvector> {
		auto* Object = Map.Objects.net_Find(Life.Id);
		auto* Body = Object ? Object->cast_entity_alive() : nullptr;
		if (!CanApplyWorkerDamage(Body) || !Body->Ready() || Body->object_removed() || !Body->g_Alive())
		{
			return std::nullopt;
		}

		Fvector Position = Body->Position();
		if (auto* Physics = Body->character_physics_support(); Physics && !Body->animation_movement_controlled() &&
			Physics->movement()->CanDriveArenaCharacter())
		{
			Physics->movement()->GetCharacterPosition(Position);
		}
		return Position;
	}, [&Map](const Fvector& Position) { return Map.IsInWorkerEmissionShelter(Position); }, [this](WorkerCombatant Life) {
		SHit Hit(WorkerEmissionImpactPower, Fvector().set(0.f, 0.f, 1.f), nullptr, BI_NONE,
			Fvector().set(0.f, 0.f, 0.f), 0.f, ALife::eHitTypeTelepatic, 0.f, false);
		Hit.GenHeader(GE_HIT, Life.Id);
		Hit.whoID = u16(-1);
		Hit.weaponID = u16(-1);
		NET_Packet Packet;
		Hit.Write_Packet(Packet);

		const auto Queued = [&] {
			xrCriticalSectionGuard Guard(WorkerEventLock);
			return WorkerEvents.Push({Packet.B.data, Packet.B.count}, Life.Birth);
		}();
		if (!Queued)
		{
			Msg("! Could not queue worker emission damage (reason=%u)", unsigned(Queued.error()));
		}
		return Queued.has_value();
	});
}

void xrServer::ApplyWorkerHit(CSE_Abstract& Target, const Multiplayer::WorkerLocalEvent& Event)
{
	auto* Creature = Target.cast_creature_abstract();
	auto& Objects = Level().Objects;
	auto* Object = Objects.net_Find(Target.ID);
	auto* Body = Object ? Object->cast_entity() : nullptr;
	const auto Victim = WorkerCombatantAt(Target.ID, Event.RegistryWatermark);
	if (!Creature || !Victim || !CanApplyWorkerDamage(Body) ||
		!Creature->g_Alive() || !Body->g_Alive())
	{
		return;
	}

	NET_Packet Packet;
	Packet.construct(Event.PacketBytes.data(), static_cast<unsigned>(Event.PacketBytes.size()));
	SHit Hit;
	Hit.Read_Packet(Packet);
	const auto Attacker = WorkerCombatantAt(Hit.whoID, Event.RegistryWatermark);
	auto* Source = Attacker ? Objects.net_Find(Attacker->Id) : nullptr;
	if (Hit.whoID != u16(-1) && (!Source || Source->getDestroy()))
	{
		return;
	}

	if (Hit.boneID != BI_NONE)
	{
		auto* Kinematics = PKinematics(Body->Visual());
		// Native creature wounds use a 64-bone index, and bone reactions
		// expect an actual sender and a bone on this model.
		if (!Source || !Kinematics || Hit.boneID >= 64 || Hit.boneID >= Kinematics->LL_BoneCount())
		{
			return;
		}
	}
	if (!_valid(Hit.dir) || Hit.dir.square_magnitude() <= EPS_S)
	{
		return;
	}

	Hit.who = Source;
	const auto Weapon = WorkerCombatantAt(Hit.weaponID, Event.RegistryWatermark);
	auto* WeaponObject = Weapon ? Objects.net_Find(Weapon->Id) : nullptr;
	if (WeaponObject && WeaponObject->getDestroy())
	{
		WeaponObject = nullptr;
	}

	const float Health = Body->GetfHealth();
	Body->SetHitInfo(Source, WeaponObject, Hit.bone(), Hit.p_in_bone_space, Hit.dir);
	Body->Hit(&Hit);
	const bool Damaged = Body->GetfHealth() < Health;
	if (Damaged)
	{
		WorkerCombat.NoteDamage(*Victim, Attacker);
		if (WorkerStalkerProbe && Attacker && Source && WeaponObject && Hit.hit_type == ALife::eHitTypeFireWound)
		{
			ObserveWorkerStalkerHit(*Attacker, *Victim, *Source, *WeaponObject);
		}
	}
	if (Body->g_Alive())
	{
		Creature->set_health(Body->GetfHealth());
	}
	else
	{
		FinalizeWorkerCreatureDeath(Target, *Victim, Attacker);
	}
	if (Damaged && Attacker && Weapon && (WorkerMutantMeleeProbe || GrenadeProbe || AnomalyDamageProbe) &&
		(Body->g_Alive() ? fsimilar(Creature->get_health(), Body->GetfHealth()) : !Creature->g_Alive()))
	{
		if (const auto* Authority = WorkerTickAuthority())
		{
			if (WorkerMutantMeleeProbe && Hit.hit_type == ALife::eHitTypeWound)
			{
				WorkerMutantMeleeProbe->ObserveWound(*Authority, *Attacker, *Victim, *Weapon);
			}
			if (GrenadeProbe && Hit.hit_type == ALife::eHitTypeExplosion)
			{
				GrenadeProbe->ObserveBlast(*Authority, *Attacker, *Victim, *Weapon);
			}
			if (AnomalyDamageProbe && Hit.hit_type == ALife::eHitTypeLightBurn)
			{
				AnomalyDamageProbe->ObserveDamage(*Authority, *Attacker, *Victim, *Weapon);
			}
		}
	}
}

void xrServer::ApplyWorkerDeath(CSE_Abstract& Target, const Multiplayer::WorkerLocalEvent& Event)
{
	if (const auto Victim = WorkerCombatantAt(Target.ID, Event.RegistryWatermark))
	{
		const auto Reported = Event.Command.Item;
		const auto Current = WorkerCombatantAt(Reported, Event.RegistryWatermark);
		FinalizeWorkerCreatureDeath(Target, *Victim, WorkerCombat.DeathSource(*Victim, Reported, Current));
	}
}

void xrServer::FinalizeWorkerCreatureDeath(CSE_Abstract& Target, Multiplayer::WorkerCombatant Victim,
	std::optional<Multiplayer::WorkerCombatant> Attacker)
{
	auto* Creature = Target.cast_creature_abstract();
	auto& Objects = Level().Objects;
	auto* Object = Objects.net_Find(Target.ID);
	auto* Body = Object ? Object->cast_entity() : nullptr;
	if (!Creature || !CanApplyWorkerDamage(Body))
	{
		return;
	}

	CObject* Killer = nullptr;
	CSE_Abstract* KillerRecord = nullptr;
	if (Attacker && WorkerCombatantAt(Attacker->Id, u64(-1)) == Attacker)
	{
		Killer = Objects.net_Find(Attacker->Id);
		KillerRecord = ID_to_entity(Attacker->Id);
	}
	if (!Killer || !KillerRecord || Killer->getDestroy())
	{
		Attacker.reset();
		Killer = nullptr;
		KillerRecord = nullptr;
	}

	if (!WorkerCombat.RecordDeath(Victim, Attacker))
	{
		return;
	}

	Creature->on_death(KillerRecord);
	Creature->set_killer_id(KillerRecord ? KillerRecord->ID : u16(-1));
	Body->FinalizeWorkerDeath(Killer);
}

void xrServer::AdvanceWorkerZones()
{
	const auto* Authority = AnomalyDamageProbe ? WorkerTickAuthority() : nullptr;
	auto& Objects = Level().Objects;
	WorkerZones.clear();
	for (u32 Index = 0; Index < Objects.o_count(); ++Index)
	{
		auto* Zone = smart_cast<CAnomalyZone*>(Objects.o_get_by_iterator(Index));
		if (Zone && !Zone->getDestroy())
		{
			if (const auto Life = WorkerCombatantAt(Zone->ID(), u64(-1)))
			{
				WorkerZones.push_back(*Life);
			}
		}
	}

	// A zone can destroy or disable objects, so each one is found again by its registered life.
	std::ranges::sort(WorkerZones, {}, &Multiplayer::WorkerCombatant::Id);
	for (const auto& Life : WorkerZones)
	{
		if (WorkerCombatantAt(Life.Id, u64(-1)) != Life)
		{
			continue;
		}
		auto* Object = Objects.net_Find(Life.Id);
		if (auto* Zone = Object && !Object->getDestroy() ? smart_cast<CAnomalyZone*>(Object) : nullptr)
		{
			if (const auto Elapsed = Zone->AdvanceWorkerTick(); Elapsed && Authority)
			{
				AnomalyDamageProbe->ObserveStep(*Authority, Life, *Elapsed, Zone->ZoneState() == CAnomalyZone::eZoneStateBlowout);
			}
		}
	}
}

