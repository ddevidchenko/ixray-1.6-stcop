#include "StdAfx.h"
#include "controller_psy_hit.h"
#include "../basemonster/base_monster.h"
#include "controller.h"
#include "../control_animation_base.h"
#include "../control_direction_base.h"
#include "../control_movement_base.h"
#include "../../../Level.h"
#include "../../../Actor.h"
#include "../../../ActorEffector.h"
#include "../../../../xrEngine/CameraBase.h"
#include "../../../CharacterPhysicsSupport.h"
#include "../../../level_debug.h"
#include "../../../ActorCondition.h"
#include "../../../HUDManager.h"
#include "../../../Inventory.h"
#include "../../../Weapon.h"
#include "../../../WeaponKnife.h"
#include "../../../ui/UIGameCustom.h"
#include "../../../visual_memory_manager.h"
#include "../../../memory_manager.h"
#include "../ai_monster_utils.h"

bool CControllerPsyHit::EnableSuicide = false;

void CControllerPsyHit::load(const char* section)
{
	m_min_tube_dist = READ_IF_EXISTS(pSettings, r_float, section, "tube_condition_min_distance", 10.0f);

	static bool SuicideEnabledStatus = false;

	if (!SuicideEnabledStatus)
	{
		EnableSuicide = EngineExternal()[EEngineExternalGame::EnableSuicideByController];
		SuicideEnabledStatus = true;
	}

	if (EnableSuicide)
	{
		FeelParams.MinDist = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_min_feel_dist", 10.0f);
		FeelParams.MaxDist = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_max_feel_dist", 30.0f);
		ControllerPsyBlockedTime = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_psyblocked_time", 5.0f);
		ControllerTime = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_time", 3.0f);
		ControllerQueueStopProb = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_queue_stop_prob", 0.95f);

		PsiUnBlockParams.MinDist = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_psi_unblock_mindist", 7.0f);
		PsiUnBlockParams.MaxDist = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_psi_unblock_maxdist", 60.0f);
		PsiUnBlockParams.MinDistProb = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_psi_unblock_mindist_prob", 0.95f);
		PsiUnBlockParams.MaxDistProb = READ_IF_EXISTS(pSettings, r_float, "gunslinger_base", "controller_psi_unblock_maxdist_prob", 0.1f);
	}
}

void CControllerPsyHit::reinit()
{
	inherited::reinit();

	IKinematicsAnimated* skel = m_object->Visual()->dcast_PKinematicsAnimated();
	m_stage[0] = skel->ID_Cycle_Safe("psy_attack_0");
	VERIFY(m_stage[0]);
	m_stage[1] = skel->ID_Cycle_Safe("psy_attack_1");
	VERIFY(m_stage[1]);
	m_stage[2] = skel->ID_Cycle_Safe("psy_attack_2");
	VERIFY(m_stage[2]);
	m_stage[3] = skel->ID_Cycle_Safe("psy_attack_3");
	VERIFY(m_stage[3]);

	Tube.Reset();
}

bool CControllerPsyHit::tube_ready() const
{
	u32 tube_condition_min_delay = 5000;
	if (CController* controller = smart_cast<CController*>(m_object))
	{
		tube_condition_min_delay = controller->m_tube_condition_min_delay;
	}

	return Tube.Ready(time(), tube_condition_min_delay);
}

bool CControllerPsyHit::Holds(const CActor& Target) const
{
	return Tube.Target() == Target.ID();
}

Multiplayer::ControllerTubeRoles CControllerPsyHit::Roles() const
{
	return Multiplayer::ResolveControllerTubeRoles(IsGameTypeSingle(), Level().IsStandaloneMapWorker(), EnableSuicide);
}

CActor* CControllerPsyHit::ChooseTarget() const
{
	// A single-player tube always takes the level's player. Elsewhere it takes the enemy when that is a player.
	if (IsGameTypeSingle())
	{
		return Actor();
	}
	const CEntityAlive* Enemy = m_object->EnemyMan.get_enemy();
	return Enemy ? const_cast<CEntityAlive*>(Enemy)->cast_actor() : nullptr;
}

CActor* CControllerPsyHit::HeldTarget() const
{
	const auto Id = Tube.Target();
	CObject* Object = Id ? Level().Objects.net_Find(*Id) : nullptr;
	return Object ? Object->cast_actor() : nullptr;
}

bool CControllerPsyHit::TargetFree(const CActor& Target) const
{
	const u16 Holder = Target.ControllerTubeHolder;
	if (Holder == u16(-1))
	{
		return true;
	}
	CObject* Object = Level().Objects.net_Find(Holder);
	CController* Other = Object ? smart_cast<CController*>(Object) : nullptr;
	const bool HolderHolds = Other && Other->m_psy_hit && Other->m_psy_hit->Holds(Target);
	return Multiplayer::ControllerTubeTargetFree(Holder, m_object->ID(), HolderHolds);
}

void CControllerPsyHit::Cue(Multiplayer::ControllerTubeCue Cue, u16 TargetId)
{
	const auto Tasks = Roles();
	if (Tasks.PresentHere)
	{
		static_cast<CController*>(m_object)->PresentTube(Cue, TargetId);
	}
	if (Tasks.Broadcast)
	{
		NET_Packet Packet;
		CGameObject::u_EventGen(Packet, GE_CONTROLLER_PSY_FIRE, m_object->ID());
		Packet.w_u16(TargetId);
		Packet.w_u8(static_cast<u8>(Cue));
		Level().Server->SendBroadcast(BroadcastCID, Packet, net_flags(true, true));
	}
}

void CControllerPsyHit::BlockWeapon(CActor& Target, bool Block)
{
	NET_Packet Packet;
	Target.u_EventGen(Packet, GEG_PLAYER_WEAPON_HIDE_STATE, Target.ID());
	Packet.w_u16(INV_STATE_BLOCK_ALL);
	Packet.w_u8(u8(Block));
	Target.u_EventSend(Packet);
}

void CControllerPsyHit::FaceTarget(const CActor& Target)
{
	SControlDirectionData* ctrl_dir = (SControlDirectionData*)m_man->data(this, ControlCom::eControlDir);
	VERIFY(ctrl_dir);
	if (ctrl_dir == nullptr)
	{
		return;
	}

	ctrl_dir->heading.target_speed = 3.f;
	ctrl_dir->heading.target_angle = m_man->direction().angle_to_target(Target.Position());
}

bool CControllerPsyHit::IsNeedPsiHitOverride()
{
	CActor* pActor = Level().CurrentControlEntity() ? Level().CurrentControlEntity()->cast_actor() : nullptr;
	return pActor && pActor->inventory().ActiveItem();
}

void CControllerPsyHit::UpdatePsiBlockFailedState(CController* monster_controller, CActor* Actor)
{
	float dist = Actor->DistToSelectedContr(monster_controller);

	float prob = 0.0f;

	if (dist <= PsiUnBlockParams.MinDist)
	{
		prob = PsiUnBlockParams.MinDistProb;
	}
	else if (dist >= PsiUnBlockParams.MaxDist)
	{
		prob = PsiUnBlockParams.MaxDistProb;
	}
	else
	{
		prob = 1.0f - (dist - PsiUnBlockParams.MinDist) / (PsiUnBlockParams.MaxDist - PsiUnBlockParams.MinDist);
		prob = prob * (PsiUnBlockParams.MaxDistProb - PsiUnBlockParams.MaxDistProb) + PsiUnBlockParams.MaxDistProb;
	}

	Actor->PsiBlockFailed = Random.randF(0.0f, 1.0f) < prob;
}

void CControllerPsyHit::OnPsyHitActivate(CController* monster_controller)
{
	CActor* Actor = Level().CurrentControlEntity() ? Level().CurrentControlEntity()->cast_actor() : nullptr;
	if (!Actor)
	{
		return;
	}

	if (Actor->ControlledTimeRemains == 0)
	{
		UpdatePsiBlockFailedState(monster_controller, Actor);
		Actor->ChangeInputRotateAngle();
	}

	Actor->ControllerPreparingStartTime = Device.dwTimeGlobal;

	if (Actor->m_bIsControllerPsiAttackPrepare)
	{
		luabind::functor<void> funct;
		if (ai().script_engine().functor(Actor->m_sControllerPsiAttackPrepare, funct))
		{
			funct("", monster_controller->ID());
		}
	}

	if ((!Actor->IsPsiBlocked() || Actor->PsiBlockFailed) && Actor->ControlledTimeRemains > 0)
	{
		Actor->ControlledTimeRemains = Actor->ControllerPrepareTime;
	}
}

bool CControllerPsyHit::TryFeelActor(CActor* Actor)
{
	if (!Actor || !Actor->g_Alive())
	{
		return false;
	}

	float Dist = m_object->Position().distance_to(Actor->Position());

	if (Dist <= FeelParams.MinDist)
	{
		return true;
	}
	else if (Dist >= FeelParams.MaxDist)
	{
		return false;
	}
	
	return ((Dist - FeelParams.MinDist) / (FeelParams.MaxDist - FeelParams.MinDist)) > Random.randF(0.0f, 1.0f);
}

bool CControllerPsyHit::check_start_conditions()
{
	if (!m_object->CanUseAbility(Multiplayer::MonsterAbility::PsyTube))
	{
		return false;
	}

	if (is_active() || m_man->is_captured_pure())
	{
		return false;
	}

	CActor* pActor = ChooseTarget();
	if (!pActor || !TargetFree(*pActor) || !see_enemy(pActor) || !tube_ready())
	{
		return false;
	}

	if (m_object->Position().distance_to(pActor->Position()) < m_min_tube_dist)
	{
		if (!Roles().Suicide || !IsNeedPsiHitOverride())
		{
			return false;
		}
	}

	return true;
}

void CControllerPsyHit::activate()
{
	CActor* pActor = ChooseTarget();
	if (!pActor)
	{
		return;
	}

	m_man->capture_pure(this);
	m_man->subscribe(this, ControlCom::eventAnimationEnd);

	m_man->path_stop(this);
	m_man->move_stop(this);

	Tube.Start(pActor->ID());
	pActor->ControllerTubeHolder = m_object->ID();

	FaceTarget(*pActor);
	play_anim();

	Cue(Multiplayer::ControllerTubeCue::Prepare, pActor->ID());

	if (Roles().Suicide)
	{
		OnPsyHitActivate(static_cast<CController*>(m_object));
	}
}

void CControllerPsyHit::deactivate()
{
	m_man->release_pure(this);
	m_man->unsubscribe(this, ControlCom::eventAnimationEnd);

	const auto TargetId = Tube.Target();
	CActor* pActor = HeldTarget();
	const bool Unblock = Tube.Finish();
	if (pActor)
	{
		if (pActor->ControllerTubeHolder == m_object->ID())
		{
			pActor->ControllerTubeHolder = u16(-1);
		}
		if (Unblock)
		{
			BlockWeapon(*pActor, false);
		}
	}

	if (TargetId)
	{
		Cue(Multiplayer::ControllerTubeCue::Release, *TargetId);
	}
}

void CControllerPsyHit::on_event(ControlCom::EEventType type, ControlCom::IEventData* data)
{
	if (type != ControlCom::eventAnimationEnd)
	{
		return;
	}

	switch (Tube.AnimationEnd())
	{
		case Multiplayer::ControllerTubeStep::Glide:
			play_anim();
			death_glide_start();
			break;
		case Multiplayer::ControllerTubeStep::Hit:
			play_anim();
			hit();
			break;
		case Multiplayer::ControllerTubeStep::Strike:
			play_anim();
			death_glide_end();
			break;
		case Multiplayer::ControllerTubeStep::Finish:
			m_man->deactivate(this);
			break;
	}
}

void CControllerPsyHit::play_anim()
{
	SControlAnimationData* ctrl_anim = (SControlAnimationData*)m_man->data(this, ControlCom::eControlAnimation);
	VERIFY(ctrl_anim);
	if (ctrl_anim == nullptr)
	{
		return;
	}
	ctrl_anim->global.set_motion(m_stage[Tube.Stage()]);
	ctrl_anim->global.actual = false;
}

namespace detail
{

bool check_actor_visibility(const Fvector trace_from, const Fvector trace_to, CObject* object)
{
	CActor* pActor = Actor();
	const float dist = trace_from.distance_to(trace_to);
	Fvector trace_dir;
	trace_dir.sub(trace_to, trace_from);


	collide::rq_result l_rq;
	l_rq.O = nullptr;
	Level().ObjectSpace.RayPick(trace_from, trace_dir, dist, collide::rqtBoth, l_rq, object);

	return l_rq.O == pActor || (l_rq.range >= dist - 0.1f);
}

} // namespace detail

extern CActor* g_actor;

bool CControllerPsyHit::see_enemy(CActor* pA)
{
	return m_object->memory().visual().visible_now(pA);
}

bool CControllerPsyHit::check_conditions_final(CActor& Target)
{
	if (!m_object->g_Alive())
	{
		return false;
	}

	if (!m_object->EnemyMan.is_enemy(&Target))
	{
		return false;
	}

	if (!Target.g_Alive())
	{
		return false;
	}

	if (m_object->Position().distance_to_xz(Target.Position()) < m_min_tube_dist - 2)
	{
		if (!Roles().Suicide || !IsNeedPsiHitOverride())
		{
			return false;
		}
	}

	return see_enemy(&Target);
}

bool CControllerPsyHit::PsiEffects(CController* monster_controller, CActor* Actor)
{
	bool PsiBlocked = Actor->IsPsiBlocked() && !Actor->PsiBlockFailed;
	bool NotSeen = !see_enemy(Actor) && !TryFeelActor(Actor);

	if ((PsiBlocked || NotSeen) && !Actor->SuicideNow && !Actor->IsSuicideInreversible())
	{
		Actor->PlanningSuicide = false;
		Actor->SuicideNow = false;
		Actor->SetHandsJitterTime(floor(ControllerPsyBlockedTime * 1000.0f));
		return NotSeen;
	}

	Actor->ControlledTimeRemains = floor(ControllerTime * 1000.0f);

	CHudItem* SuicideItem = Actor->inventory().ActiveItem() ? Actor->inventory().ActiveItem()->cast_hud_item() : nullptr;

	if (Actor->GetDevice() || SuicideItem && !Actor->CanUseItemForSuicide(SuicideItem))
	{
		Actor->PlanningSuicide = Actor->CanUseItemForSuicide(SuicideItem);
		Actor->SuicideNow = false;
		return !SuicideItem || (!(SuicideItem->GetState() == CHUDState::eHidden || SuicideItem->GetState() == CHUDState::eHiding));
	}

	if (!SuicideItem)
	{
		if (Actor->CanUseItemForSuicide(Actor->inventory().ItemFromSlot(KNIFE_SLOT) ? Actor->inventory().ItemFromSlot(KNIFE_SLOT)->cast_hud_item() : nullptr))
		{
			Actor->PlanningSuicide = true;
			return true;
		}
		else
		{
			Actor->PlanningSuicide = false;
			return false;
		}
	}

	CWeaponKnife* SuicideKnife = SuicideItem ? SuicideItem->cast_weapon_knife() : nullptr;

	if (SuicideKnife)
	{
		Actor->ControlledTimeRemains = floor((SuicideKnife->ControllerTime > 0.0f ? SuicideKnife->ControllerTime : (Actor->ControlledTimeRemains / 1000.0f)) * 1000.0f);
		Actor->PlanningSuicide = true;

		if (!Actor->SuicideNow && SuicideKnife->GetNextState() != CWeapon::eSuicide && SuicideKnife->GetNextState() != CWeapon::eFire && SuicideKnife->GetNextState() != CWeapon::eFire2)
		{
			SuicideKnife->SwitchState(CWeapon::eSuicide);
			Actor->SuicideNow = true;
		}

		return true;
	}

	CWeapon* SuicideWeapon = SuicideItem->cast_weapon();

	if (SuicideWeapon && SuicideWeapon->IsGrenadeMode())
	{
		bool CanSwitchGL = SuicideWeapon->ControllerCanSwitchGL;
		bool CanShootGL = SuicideWeapon->ControllerCanShootGL;
		if (CanShootGL && SuicideWeapon->GetCurrentElapsed(true) > 0 && SuicideWeapon->ControllerShootGLMinDist < m_object->Position().distance_to(Actor->Position()))
		{
		}
		else if (CanSwitchGL && SuicideWeapon->GetAmmoElapsed() + SuicideWeapon->GetAmmoChamberElapsed() > 0 && !SuicideWeapon->IsMisfire())
		{
			SuicideWeapon->SwitchState(CWeapon::eSwitch);
			Actor->PlanningSuicide = true;
			Actor->SuicideNow = false;
			return true;
		}
		else
		{
			Actor->g_PerformDrop();
			return true;
		}
	}
	else if (SuicideWeapon && (SuicideWeapon->cast_weapon_rg6() || SuicideWeapon->cast_weapon_rpg7()))
	{
		if (SuicideWeapon->ControllerShootExplMinDist > m_object->Position().distance_to(Actor->Position()))
		{
			Actor->g_PerformDrop();
			return true;
		}
	}

	Actor->PlanningSuicide = false;
	Actor->SuicideNow = false;

	if (SuicideWeapon)
	{
		if (SuicideWeapon->SuicideByAnimation)
		{
			Actor->SuicideNow = SuicideWeapon->GetNextState() == CWeapon::eSuicide || (Actor->LastShotDoneTime > 0);
			if (!Actor->SuicideNow)
			{
				SuicideWeapon->SwitchState(CWeapon::eSuicide);
				Actor->SuicideNow = true;
			}

			if (Actor->SuicideNow)
			{
				Actor->ControlledTimeRemains = floor((SuicideWeapon->ControllerTime > 0.0f ? SuicideWeapon->ControllerTime : (Actor->ControlledTimeRemains / 1000.0f)) * 1000.0f);
			}

			Actor->PlanningSuicide = true;
		}
		else
		{
			if (SuicideWeapon->CanStartAction(Actor))
			{
				Actor->SuicideNow = true;
				Actor->ControlledTimeRemains = floor((SuicideWeapon->ControllerTime > 0.0f ? SuicideWeapon->ControllerTime : (Actor->ControlledTimeRemains / 1000.0f)) * 1000.0f);
			}
			Actor->PlanningSuicide = true;
		}

		if (SuicideWeapon->IsWorking())
		{
			if (ControllerQueueStopProb >= ::Random.randF(0.0f, 1.0f))
			{
				SuicideWeapon->StopShooting();
			}
		}
	}

	return true;
}

bool CControllerPsyHit::PsiStart(CController* monster_controller)
{
	CActor* Actor = Level().CurrentControlEntity() ? Level().CurrentControlEntity()->cast_actor() : nullptr;
	if (!Actor)
	{
		return false;
	}

	bool result = PsiEffects(monster_controller, Actor);

	if (!Actor->inventory_disabled())
	{
		CurrentGameUI()->HideShownDialogs();
		Actor->set_inventory_disabled(true);
		Actor->set_pda_disabled(true);
		Actor->set_use_disabled(true);

		if (!Level().is_block_action(kWPN_1))
		{
			Level().block_action(kWPN_1);
		}

		if (!Level().is_block_action(kWPN_2))
		{
			Level().block_action(kWPN_2);
		}

		if (!Level().is_block_action(kWPN_3))
		{
			Level().block_action(kWPN_3);
		}

		if (!Level().is_block_action(kWPN_4))
		{
			Level().block_action(kWPN_4);
		}

		if (!Level().is_block_action(kWPN_5))
		{
			Level().block_action(kWPN_5);
		}

		if (!Level().is_block_action(kWPN_6))
		{
			Level().block_action(kWPN_6);
		}

		if (!Level().is_block_action(kWPN_7))
		{
			Level().block_action(kWPN_7);
		}

		if (!Level().is_block_action(kDROP))
		{
			Level().block_action(kDROP);
		}

		if (!Level().is_block_action(kUSE))
		{
			Level().block_action(kUSE);
		}

		if (!Level().is_block_action(kQUICK_USE_1))
		{
			Level().block_action(kQUICK_USE_1);
		}

		if (!Level().is_block_action(kQUICK_USE_2))
		{
			Level().block_action(kQUICK_USE_2);
		}

		if (!Level().is_block_action(kQUICK_USE_3))
		{
			Level().block_action(kQUICK_USE_3);
		}

		if (!Level().is_block_action(kQUICK_USE_4))
		{
			Level().block_action(kQUICK_USE_4);
		}

		if (!Level().is_block_action(kUSE_BANDAGE))
		{
			Level().block_action(kUSE_BANDAGE);
		}

		if (!Level().is_block_action(kUSE_MEDKIT))
		{
			Level().block_action(kUSE_MEDKIT);
		}

		if (!Level().is_block_action(kINVENTORY))
		{
			Level().block_action(kINVENTORY);
		}

		if (!Level().is_block_action(kACTIVE_JOBS))
		{
			Level().block_action(kACTIVE_JOBS);
		}

		if (!Level().is_block_action(kMAP))
		{
			Level().block_action(kMAP);
		}

		if (!Level().is_block_action(kCONTACTS))
		{
			Level().block_action(kCONTACTS);
		}

		if (!Level().is_block_action(kQUICK_BOLT))
		{
			Level().block_action(kQUICK_BOLT);
		}

		if (!Level().is_block_action(kQUICK_GRENADE))
		{
			Level().block_action(kQUICK_GRENADE);
		}
	}

	if (result)
	{
		bool Found = false;
		for (const auto& Contr : Actor->ActiveControllers)
		{
			if (Contr == monster_controller)
			{
				Found = true;
				break;
			}
		}

		if (!Found)
		{
			Actor->AddActiveController(monster_controller);
		}

		if ((Actor->PlanningSuicide || Actor->SuicideNow) && Actor->m_bIsControllerSuicideAttack)
		{
			luabind::functor<void> funct;
			if (ai().script_engine().functor(Actor->m_sControllerSuicideAttack, funct))
			{
				funct("", monster_controller->ID());
			}
		}
	}
	else
	{
		if (Actor->m_bIsControllerStdAttack)
		{
			luabind::functor<void> funct;
			if (ai().script_engine().functor(Actor->m_sControllerStdAttack, funct))
			{
				funct("", monster_controller->ID());
			}
		}
	}

	return result;
}

void CControllerPsyHit::death_glide_start()
{
	CActor* pActor = HeldTarget();
	const auto Tasks = Roles();
	if (!pActor || !check_conditions_final(*pActor) || (Tasks.Suicide && PsiStart(static_cast<CController*>(m_object))))
	{
		m_man->deactivate(this);
		return;
	}

	Cue(Multiplayer::ControllerTubeCue::Glide, pActor->ID());

	if (Tasks.PushHere)
	{
		static_cast<CController*>(m_object)->PushTubeTarget(*pActor);
	}

	if (Tasks.BlockWeapon)
	{
		BlockWeapon(*pActor, true);
		Tube.Block();
	}

	FaceTarget(*pActor);
}

void CControllerPsyHit::hit()
{
	if (const auto TargetId = Tube.Target())
	{
		Cue(Multiplayer::ControllerTubeCue::Hit, *TargetId);
	}
}

void CControllerPsyHit::death_glide_end()
{
	if (CActor* pActor = HeldTarget())
	{
		m_object->Hit_Psy(pActor, static_cast<CController*>(m_object)->m_tube_damage);
	}

	if (const auto TargetId = Tube.Target())
	{
		Cue(Multiplayer::ControllerTubeCue::Strike, *TargetId);
	}

	Tube.Strike(time());
}

void CControllerPsyHit::update_frame()
{
}

void CControllerPsyHit::on_death()
{
	if (!is_active())
	{
		return;
	}

	m_man->deactivate(this);
}
