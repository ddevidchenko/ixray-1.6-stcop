#include "StdAfx.h"
#include "../../PhysicsShellHolder.h"
#include "telekinetic_object.h"
#include "telekinesis.h"

#include "CharacterPhysicsSupport.h"
#include "../../../xrPhysics/PhysicsShell.h"
#include "../../../xrPhysics/MathUtils.h"
#include "WeaponMagazined.h"
#include "Grenade.h"
#include "HUDManager.h"
#include "WeaponMagazinedWGrenade.h"
#include "../../Level.h"
#include "poltergeist/poltergeist.h"
#include "../../xrEngine/xr_ioc_cmd.h"
#include "../../Inventory.h"
#include "../../ActorCondition.h"

void SCollisionHitCallback::call(IPhysicsShellHolder* ph_shell, float min_collision_speed, float max_collision_speed, float& collision_speed, float& health_loss, ICollisionDamageInfo* di)
{
	health_loss = 0.f;
	object->set_collision_hit_callback(nullptr);
}

STelekineticObject::STelekineticObject(const STelekineticObjectParams& tele_params) : params(tele_params)
{
	STelekineticObject::switch_state(ETelekineticState::TS_RAISE);
	this->params.target_height = params.object->Position().y + this->params.target_height;
}

void STelekineticObject::set_sound(const ref_sound& snd_hold, const ref_sound& snd_throw)
{
	sound_hold.clone(snd_hold, st_Effect, sg_SourceType);
	sound_throw.clone(snd_throw, st_Effect, sg_SourceType);
}

void STelekineticObject::set_particle(shared_str& particles_sect)
{
	particle_sect = particles_sect;
}

void STelekineticObject::start_object_particles()
{
	TParticlesPlayer* PPlayer = params.object->GetOrCreateComponent<TParticlesPlayer>();
	PPlayer->StartParticles(particle_sect, Fvector().set(0.0f, 0.1f, 0.0f), params.object->ID());
}

void STelekineticObject::stop_object_particles()
{
	TParticlesPlayer* PPlayer = params.object->GetOrCreateComponent<TParticlesPlayer>();
	PPlayer->StopParticles(particle_sect, BI_NONE, true);
}

void STelekineticObject::raise_update()
{
	if (check_height() || check_raise_time_out())
	{
		prepare_keep();
	}
	else if (params.rotate_object)
	{
		rotate();
	}
}

void STelekineticObject::keep_update()
{
	if (keep_time_elapsed())
	{
		release();
	}
}

void STelekineticObject::throw_update()
{
	if (throw_time_elapsed())
	{
		release();
	}
}

void STelekineticObject::update_state()
{
	switch (get_state())
	{
		case ETelekineticState::TS_RAISE:
			raise_update();
			break;

		case ETelekineticState::TS_KEEP:
			keep_update();
			break;

		case ETelekineticState::TS_THROW:
			throw_update();
			break;

		case ETelekineticState::TS_NONE:
			break;
	}
}

namespace
{
Multiplayer::TelekineticTarget TargetOf(CEntityAlive& Struck)
{
	if (Struck.cast_actor())
	{
		return Multiplayer::TelekineticTarget::Actor;
	}
	return Struck.cast_stalker() ? Multiplayer::TelekineticTarget::Stalker : Multiplayer::TelekineticTarget::Other;
}

// The native single-player reaction: the local player may drop the active item or device and plays a kick animation.
void ReactLocally(CActor& Player, float HealthLoss, float Stamina, const Fvector& ThrownPosition, const Fvector& StruckPosition)
{
	bool Kick = false;
	PIItem ActiveItem = Player.inventory().ActiveItem();
	CCustomDevice* HeldDevice = Player.GetDevice();
	if (ActiveItem || HeldDevice)
	{
		if (::Random.randF(0.0f, 1.0f) < HealthLoss - Stamina)
		{
			if (ActiveItem && !Player.inventory().SlotIsPersistent(ActiveItem->BaseSlot()) &&
				!Player.inventory().Action(kDROP, CMD_STOP))
			{
				Player.g_PerformDrop();
				Kick = true;
			}

			if (HeldDevice)
			{
				HeldDevice->SetDropManual(TRUE);
				Kick = true;
			}
		}
	}
	else
	{
		Kick = true;
	}

	if (!Kick || Player.HudAnimator()->IsAnyAnimatorActive())
	{
		return;
	}

	Fvector HitDirection;
	HitDirection.sub(StruckPosition, ThrownPosition);
	HitDirection.normalize();
	Player.inventory().SetActiveSlot(NO_ACTIVE_SLOT);

	const shared_str& Animator =
		HitDirection.dotproduct(Device.vCameraDirection) < 0.0f ? Player.m_sFrontKickAnimator : Player.m_sBackKickAnimator;
	if (Animator.size() > 0)
	{
		Player.HudAnimator()->ItemAnimator()->StartAnimator(Animator);
	}
}
} // namespace

void Telekinesis::ApplyImpact(CPhysicsShellHolder& Thrown, CPhysicsShellHolder& Struck, const Fvector& ThrownPosition, const Fvector& StruckPosition, const Multiplayer::TelekineticHitFactors& Factors, bool Collides)
{
	CEntityAlive* Target = Struck.cast_entity_alive();
	if (!Target)
	{
		return;
	}

	CActor* StruckActor = Struck.cast_actor();
	Multiplayer::TelekineticContact Contact;
	Contact.Target = TargetOf(*Target);
	Contact.Collides = Collides;
	Contact.Alive = Target->g_Alive();
	Contact.Invulnerable = Target->cast_creature() && Target->cast_creature()->invulnerable();
	Contact.Worker = Level().IsStandaloneMapWorker();
	Contact.LocalActor = StruckActor && StruckActor == Actor();
	Contact.GodMode = GodMode();
	Contact.Difficulty = u32(g_SingleGameDifficulty);

	const auto Impact = Multiplayer::ResolveTelekineticImpact(Factors, Contact);
	if (!Impact.Hits())
	{
		return;
	}

	const float HealthLoss = Impact.HealthFactor * Target->conditions().GetMaxHealth();
	if (Impact.DrainsStamina && StruckActor)
	{
		const float Stamina = StruckActor->conditions().GetPower();
		if (const auto Drained = Multiplayer::DrainedStamina(Stamina, HealthLoss))
		{
			StruckActor->conditions().SetPower(*Drained);
		}
		else if (Impact.LocalReaction)
		{
			ReactLocally(*StruckActor, HealthLoss, Stamina, ThrownPosition, StruckPosition);
		}
	}

	Fvector Velocity;
	Thrown.PHGetLinearVell(Velocity);
	SHit Hit = {
		HealthLoss,
		Velocity.GetNormalizedCopy(),
		&Thrown,
		Target->character_physics_support()->movement()->ContactBone(),
		Thrown.Position(),
		0.f,
		ALife::EHitType::eHitTypeStrike,
		0.0f,
		false
	};

	NET_Packet Packet;
	Hit.GenHeader(GE_HIT, Target->ID());
	Hit.whoID = Thrown.ID();
	Hit.weaponID = Thrown.ID();
	Hit.Write_Packet(Packet);
	CEntityAlive::u_EventSend(Packet);
}

void STelekineticObject::switch_state(ETelekineticState new_state)
{
	u32 current_time = time();

	switch (new_state)
	{
		case ETelekineticState::TS_RAISE:
			time_raise_started = current_time;
			break;
		case ETelekineticState::TS_KEEP:
			time_keep_started = current_time;
			break;
		case ETelekineticState::TS_THROW:
			time_throw_started = current_time;
			break;
		case ETelekineticState::TS_NONE:
			break;
	}

	state = new_state;
}

void STelekineticObject::raise(float ph_step)
{
	if (!params.object || !params.object->m_pPhysicsShell || !params.object->m_pPhysicsShell->isActive())
	{
		return;
	}

	ph_step *= params.strength;

	Fvector dir;
	dir.set(0.f, 1.f, 0.f);
	dir.mul(params.strength * params.strength);
	dir.mul(ph_step);

	if (OnServer())
	{
		params.object->m_pPhysicsShell->get_ElementByStoreOrder(0)->applyGravityAccel(dir);
	}

	update_hold_sound();
}

void STelekineticObject::prepare_keep()
{
	switch_state(ETelekineticState::TS_KEEP);
	time_keep_updated = 0;
}

bool STelekineticObject::keep_time_elapsed() const
{
	return time_keep_started + params.time_to_keep < time();
}

bool STelekineticObject::throw_time_elapsed() const
{
	return time_throw_started + DELAY_AFTER_THROW < time();
}

void STelekineticObject::perform_keep_object(float ph_step)
{
	if (!params.object || !params.object->m_pPhysicsShell || !params.object->m_pPhysicsShell->isActive())
	{
		return;
	}

	Fvector dir;
	float current_height = params.object->Position().y;

	if (current_height >= params.target_height)
	{
		dir.set(0.f, -1.f, 0.f);
	}
	
	if (current_height <= params.target_height)
	{
		dir.set(0.f, 1.f, 0.f);
	}

	dir.mul(5.f);

	if (OnServer())
	{
		params.object->m_pPhysicsShell->get_ElementByStoreOrder(0)->applyGravityAccel(dir);
	}

	time_keep_updated = time();
	update_hold_sound();
}

void STelekineticObject::release()
{
	if (!params.object || !params.object->m_pPhysicsShell)
	{
		return;
	}

	Fvector random_dir;
	random_dir.random_dir();
	random_dir.normalize();

	params.object->m_pPhysicsShell->set_ApplyByGravity(true);

	if (OnServer())
	{
		params.object->m_pPhysicsShell->applyImpulseTrace(params.object->Position(), random_dir, params.object->m_pPhysicsShell->getMass() * 2.f);
	}

	stop_object_particles();
	switch_state(ETelekineticState::TS_NONE);
}

void STelekineticObject::throw_object_time(const Fvector& target, float time)
{
	switch_state(ETelekineticState::TS_THROW);

	if (!params.object || !params.object->m_pPhysicsShell || !params.object->m_pPhysicsShell->isActive())
	{
		return;
	}

	// включить гравитацию
	params.object->m_pPhysicsShell->set_ApplyByGravity(true);

	Fvector transference;
	transference.sub(target, params.object->Position());
	TransferenceToThrowVel(transference, time, params.object->EffectiveGravity());

	if (params.telekinesis)
	{
		params.telekinesis->ArmImpact(*params.object, params.hit_factors);
	}

	params.object->m_pPhysicsShell->applyImpulseTrace(params.object->Position(), transference, params.object->m_pPhysicsShell->getMass());

	if (sound_throw.handle() && sound_hold.is_playing())
	{
		sound_hold.stop();
		sound_throw.play_at_pos(params.object, params.object->Position());
	}
	stop_object_particles();
}

void STelekineticObject::throw_object(const Fvector& target, float power)
{
	switch_state(ETelekineticState::TS_THROW);

	if (!params.object || !params.object->m_pPhysicsShell || !params.object->m_pPhysicsShell->isActive())
	{
		return;
	}

	// вычислить направление
	Fvector dir;
	dir.sub(target, params.object->Position());
	dir.normalize();

	// включить гравитацию
	params.object->m_pPhysicsShell->set_ApplyByGravity(true);

	if (OnServer())
	{
		for (u32 i = 0; i < params.object->m_pPhysicsShell->get_ElementsNumber(); i++)
		{
			params.object->m_pPhysicsShell->get_ElementByStoreOrder(static_cast<u16>(i))->applyImpulse(dir, power * 20.f * params.object->m_pPhysicsShell->getMass() / params.object->m_pPhysicsShell->Elements().size());
		}
	}
}

bool STelekineticObject::check_height() const
{
	return params.object ? params.object->Position().y > params.target_height : true;
}

bool STelekineticObject::check_raise_time_out() const
{
	if (time_raise_started + RAISE_MAX_TIME < time())
	{
		return true;
	}
	return false;
}

void STelekineticObject::enable() const
{
	if (params.object->m_pPhysicsShell)
	{
		params.object->m_pPhysicsShell->Enable();
	}
}

void STelekineticObject::rotate() const
{
	if (!params.object || !params.object->m_pPhysicsShell || !params.object->m_pPhysicsShell->isActive())
	{
		return;
	}

	Fvector dir;
	dir.random_dir();
	dir.normalize();

	if (OnServer())
	{
		params.object->m_pPhysicsShell->applyImpulse(dir, 2.5f * params.object->m_pPhysicsShell->getMass());
	}
}

void STelekineticObject::update_hold_sound()
{
	if (sound_hold.handle())
	{
		return;
	}

	if (sound_hold.is_playing())
	{
		sound_hold.set_position(params.object->Position());
	}
	else
	{
		sound_hold.play_at_pos(params.object, params.object->Position());
	}
}

// -------------------- WEAPON CONTROLLER --------------------

STelekineticWeaponObject::STelekineticWeaponObject(const STelekineticWeaponParams& weapon_params, const STelekineticObjectParams& tele_params) : 
	STelekineticObject(tele_params), weapon_params(weapon_params), weapon(smart_cast<CWeaponMagazined*>(tele_params.object))
{
	STelekineticWeaponObject::switch_state(ETelekineticState::TS_RAISE);
	initial_weapon_condition = weapon ? weapon->GetCondition() : 1.f;
}

void STelekineticWeaponObject::setup_local_weapon_things()
{
	// Single player and map workers own the monster's shots. Other clients leave the weapon alone.
	const bool Worker = Level().IsStandaloneMapWorker();
	if (weapon == nullptr || weapon_setup || (!IsGameTypeSingle() && !Worker))
	{
		return;
	}

	CBaseMonster* Monster = weapon_params.telekinetic_enemy->get_self();
	backup_weapon_fire_mode = weapon->GetQueueSize();
	weapon->SetInitiator(Monster->ID());
	// WEAPON_ININITE_QUEUE (-1) = auto, 1 = single, 2 = burst
	weapon->SetQueueSize(WEAPON_ININITE_QUEUE); // чтобы пистолетам задать режим стрельбы auto
	if (Worker && Monster->UsesWorkerSteering())
	{
		weapon->LiftForWorker(Monster->ID());
	}
	weapon_setup = true;
}

void STelekineticWeaponObject::restore_global_weapon_things()
{
	if (weapon == nullptr || !weapon_setup)
	{
		return;
	}
	weapon->DropWorkerLift();
	weapon->SetInitiator(-1);
	weapon->SetQueueSize(backup_weapon_fire_mode);
	weapon_setup = false;
}

void STelekineticWeaponObject::abandon()
{
	stop_object_particles();
	weapon_end_shooting();
	restore_global_weapon_things();
}

#ifdef DEBUG_DRAW
void STelekineticWeaponObject::debug_draw()
{
	const CEntityAlive* enemy_ = weapon_params.telekinetic_enemy->get_enemy();
	if (!enemy_)
	{
		return;
	}

	Fvector enemy_pos = enemy_->Position();
	Fvector enemy_dir = enemy_pos - weapon->Position();

	float distance_to_enemy = enemy_dir.magnitude();

	shared_str state_text;

	switch (get_state())
	{
		case ETelekineticState::TS_RAISE:
			state_text = shared_str().printf("Raising %d ms", time() - time_raise_started);
			break;

		case ETelekineticState::TS_KEEP:
			state_text = shared_str().printf("Keeping %d ms", time_keep_started + params.time_to_keep - time());
			break;

		case ETelekineticState::TS_THROW:
			state_text = shared_str().printf("Throw %d ms", time_throw_started + DELAY_AFTER_THROW - time());
			break;

		case ETelekineticState::TS_NONE:
			state_text = "NONE";
			break;
	}

	shared_str queue_type;

	switch (weapon->GetQueueSize())
	{
		case WEAPON_ININITE_QUEUE:
			queue_type = "AUTO";
			break;

		case 0:
			queue_type = "SINGLE";
			break;

		case 1:
			queue_type = "BURST";
			break;
	}

	shared_str time_to_shoot_end;

	switch (weapon->IsWorking())
	{
		case true:
		{
			u32 shot_interval = static_cast<u32>(weapon->getRPM() * 1000.f);
			u32 shot_time = fire_cycle.NextPhase() - fire_cycle.PhaseStart();
			u32 doing_shoots = shot_time / shot_interval;

			time_to_shoot_end = shared_str().printf("Time to shoot end: %u, doing %u shots", fire_cycle.NextPhase() - time(), doing_shoots);
		}
		break;

		case false:
			time_to_shoot_end = shared_str().printf("Time to start shoot: %u", fire_cycle.NextPhase() - time());
			break;
	}

	shared_str main_text = shared_str().printf(
		"Ammo %d/%d | Distance to enemy: %.2f m | State: %s | Weapon dispersion: %.3f | Queue type: %s | %s",
		weapon->GetAmmoElapsed(),
		weapon->GetAmmoMagSize(),
		distance_to_enemy,
		state_text.c_str(),
		weapon->getFireDispersionBase(),
		queue_type.c_str(),
		time_to_shoot_end.c_str()
	);

	HUD().world_prims.append_text3d(weapon->Position(), main_text);
	HUD().world_prims.append_line(weapon->get_LastFP(), Fvector().mad(weapon->get_LastFP(), weapon->get_LastFD(), weapon_params.telekinetic_enemy->get_tele_distance()), color_rgba(0, 255, 0, 255));
}
#endif

void STelekineticWeaponObject::update_auto_aim()
{
	if (weapon->GetAmmoElapsed() <= 0)
	{
		return;
	}

	if (weapon->IsMisfire())
	{
		return;
	}

	const CEntityAlive* enemy = weapon_params.telekinetic_enemy->get_enemy();

	if (enemy == nullptr)
	{
		return;
	}

	Fvector pos = smart_cast<CGameObject*>(weapon_params.telekinetic_enemy)->Position();
	float current_distance = enemy->Position().distance_to_sqr(pos);
	float max_tele_work_distance = _sqr(weapon_params.telekinetic_enemy->get_tele_distance());

	if (current_distance > max_tele_work_distance)
	{
		return;
	}

	float angular_speed = 0.f;
	switch (g_SingleGameDifficulty)
	{
		case egdNovice:
			angular_speed = weapon_params.novice_difficulty_angular_speed;
			break;

		case egdStalker:
			angular_speed = weapon_params.stalker_difficulty_angular_speed;
			break;

		case egdVeteran:
			angular_speed = weapon_params.veteran_difficulty_angular_speed;
			break;

		case egdMaster:
			angular_speed = weapon_params.master_difficulty_angular_speed;
			break;

		case egdCount:
		case egd_force_u32:
			angular_speed = 0.f;
			break;
	}
	Fvector target_dir;
	target_dir.normalize_safe(enemy->Center() - weapon->get_LastFP(true));

	Fvector current_dir;
	current_dir.normalize_safe(weapon->XFORM().k);
	
	Fvector rotation_axis;
	rotation_axis.crossproduct(current_dir, target_dir);
	
	float sin = rotation_axis.magnitude();
	float cos = current_dir.dotproduct(target_dir);

	float angle;

	if (sin < EPS_L)
	{
		if (cos > 0.f)
		{
			return;
		}

		Fvector temp = fabsf(current_dir.x) < .9f ? Fvector().set(1.f, 0.f, 0.f) : Fvector().set(0.f, 1.f, 0.f);
		rotation_axis.crossproduct(current_dir, temp).normalize_safe();
		angle = PI;
	}
	else
	{
		rotation_axis.mul(1.f / sin);
		angle = atan2f(sin, cos);
	}

	Fvector angular_vel;
	angular_vel.mul(rotation_axis, angle * deg2rad(angular_speed));
	weapon->m_pPhysicsShell->set_AngularVel(angular_vel);
}

bool STelekineticWeaponObject::can_shoot()
{
	const CEntityAlive* enemy_ = weapon_params.telekinetic_enemy->get_enemy();

	if (enemy_ == nullptr)
	{
		return false;
	}

	if (weapon == nullptr)
	{
		return false;
	}

	if (weapon->GetAmmoElapsed() + weapon->GetAmmoChamberElapsed() <= 0)
	{
		return false;
	}

	if (!enemy_->g_Alive() || !weapon_params.telekinetic_enemy->get_self()->g_Alive())
	{
		return false;
	}

	// A map worker fires a lifted weapon only on its firearm lane, which takes primary cartridges.
	if (Level().IsStandaloneMapWorker() && !weapon->UsesWorkerLiftedFirearm())
	{
		return false;
	}

	switch (g_SingleGameDifficulty)
	{
		case egdNovice:
		{
			if (!is_enemy_tracing(weapon_params.novice_difficulty_error_angle))
			{
				return false;
			}
		}
		break;

		case egdStalker:
		{
			if (!is_enemy_tracing(weapon_params.stalker_difficulty_error_angle))
			{
				return false;
			}
		}
		break;

		case egdVeteran:
		{
			if (!is_enemy_tracing(weapon_params.veteran_difficulty_error_angle))
			{
				return false;
			}
		}
		break;

		case egdMaster:
		{
			if (!is_enemy_tracing(weapon_params.master_difficulty_error_angle))
			{
				return false;
			}
		}
		break;
	}
	return true;
}

void STelekineticWeaponObject::update_fire()
{
	if (weapon->UsesWorkerLiftedFirearm())
	{
		// Trace from the pose the last physics step solved.
		(void)weapon->RefreshLiftedFireDependencies();
	}

	const Multiplayer::TelekineticFireStep Step{time(), can_shoot(), weapon->IsWorking(), static_cast<u32>(weapon->getRPM() * 1000.f), static_cast<u32>(std::max(0, weapon->GetAmmoMagSize()))};
	const auto Command = fire_cycle.Advance(Step, [](u32 Limit)
											{ return static_cast<u32>(Random.randI(1, static_cast<int>(Limit))); });
	if (Command == Multiplayer::TelekineticFireCommand::Stop)
	{
		weapon->FireEnd();
	}
	else if (Command == Multiplayer::TelekineticFireCommand::Start)
	{
		if (weapon->IsGrenadeMode())
		{
			weapon->cast_weapon_magazined_w_grenade()->state_Fire(Device.fTimeDelta, nullptr);
			weapon->FireEnd();
			return;
		}
		weapon->FireStart();
	}
}

void STelekineticWeaponObject::weapon_end_shooting()
{
	weapon->FireEnd();
}

bool STelekineticWeaponObject::is_enemy_tracing(float threshold)
{
	CEntityAlive* enemy = weapon_params.telekinetic_enemy->get_enemy();

	if (enemy == nullptr)
	{
		return false;
	}

	const Fvector& fire_pos = weapon->get_LastFP();

	Fvector dir_to_enemy;
	dir_to_enemy.sub(enemy->Center(), fire_pos);
	float dist = fire_pos.distance_to(enemy->Center());
	dir_to_enemy.normalize();
	collide::rq_result rq_result;
	Level().ObjectSpace.RayPick(
		fire_pos,
		dir_to_enemy,
		dist,
		collide::rqtBoth,
		rq_result,
		weapon
	);

	float dot = weapon->get_LastFD().dotproduct(dir_to_enemy);
	return rq_result.O == enemy && dot >= cosf(deg2rad(threshold));
}

void STelekineticWeaponObject::perform_keep_object(float ph_step)
{
	inherited::perform_keep_object(ph_step);
	update_auto_aim();
}

void STelekineticWeaponObject::keep_update()
{
	inherited::keep_update();
	if (get_state() != ETelekineticState::TS_KEEP)
	{
		return;
	}

	// A hit drops the weapon.
	if (weapon->GetCondition() < initial_weapon_condition)
	{
		release();
		return;
	}
	update_fire();
}

bool STelekineticWeaponObject::can_be_thrown()
{
	u32 current_elapsed = weapon->GetCurrentElapsed(weapon->IsGrenadeMode());
	u32 current_chamber = weapon->GetAmmoChamberElapsed();

	return current_elapsed + current_chamber <= 0 || weapon->IsMisfire();
}

void STelekineticWeaponObject::release()
{
	inherited::release();
	weapon_end_shooting();
}

void STelekineticWeaponObject::switch_state(ETelekineticState new_state)
{
	inherited::switch_state(new_state);

	if (state == ETelekineticState::TS_RAISE)
	{
		weapon->SetCanTake(true);
		setup_local_weapon_things();
	}

	if (state == ETelekineticState::TS_THROW || new_state == ETelekineticState::TS_NONE)
	{
		weapon_end_shooting();
		restore_global_weapon_things();
	}
}

// -------------------- GRENADE CONTROLLER --------------------

STelekineticGrenadeObject::STelekineticGrenadeObject(ITelekineticEnemy* tele_enemy, const STelekineticObjectParams& tele_params) : 
	STelekineticObject(tele_params), telekinetic_enemy(tele_enemy), grenade(smart_cast<CGrenade*>(tele_params.object))
{
	STelekineticGrenadeObject::switch_state(ETelekineticState::TS_RAISE);
}

#ifdef DEBUG_DRAW
void STelekineticGrenadeObject::debug_draw()
{
	shared_str state_text;

	switch (get_state())
	{
		case ETelekineticState::TS_RAISE:
			state_text = shared_str().printf("Raising %d ms", time() - time_raise_started);
			break;

		case ETelekineticState::TS_KEEP:
			state_text = shared_str().printf("Keeping %d ms", time_keep_started + params.time_to_keep - time());
			break;

		case ETelekineticState::TS_THROW:
			state_text = shared_str().printf("Throw %d ms", time_throw_started + DELAY_AFTER_THROW - time());
			break;

		case ETelekineticState::TS_NONE:
			state_text = "NONE";
			break;
	}

	HUD().world_prims.append_text3d(grenade->Position(), state_text);
}
#endif

void STelekineticGrenadeObject::switch_state(ETelekineticState new_state)
{
	inherited::switch_state(new_state);
}

void STelekineticGrenadeObject::perform_keep_object(float ph_step)
{
	inherited::perform_keep_object(ph_step);

	const CEntityAlive* enemy = telekinetic_enemy->get_enemy();

	if (enemy == nullptr)
	{
		return;
	}

	if (grenade->destroy_time() == grenade_initial_time)
	{
		grenade->State(CGrenade::eThrowStart);
		grenade->set_destroy_time(time_to_explode);
	}
}

bool STelekineticGrenadeObject::can_be_thrown()
{
	// An unarmed grenade can be thrown at once. Map workers measure the fuse in simulation ticks.
	const auto SinceArming = grenade->FuseSinceArming();
	return !SinceArming || *SinceArming > throw_threshold;
}

bool STelekineticGrenadeObject::can_be_picked_up()
{
	if (grenade->destroy_time() != grenade_initial_time)
	{
		return false;
	}

	return true;
}
