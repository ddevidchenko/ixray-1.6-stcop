#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "Entity.h"
#include "Actor.h"
#include "Hit.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../Include/xrRender/Kinematics.h"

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
	if (Body->GetfHealth() < Health)
	{
		WorkerCombat.NoteDamage(*Victim, Attacker);
		if (WeaponObject && Hit.hit_type == ALife::eHitTypeFireWound)
		{
			ObserveWorkerStalkerHit(Source, *Body, *WeaponObject);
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

