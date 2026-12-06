#pragma once
#include "../xrPhysics/ExtendedGeom.h"
#include "PhysicsShellHolder.h"
#include "Multiplayer/TelekineticFireCycle.h"
#include "Multiplayer/TelekineticImpact.h"

class CGameObject;
class CPhysicsShellHolder;
class CPHUpdateObject;
class CTelekinesis;
class CWeaponMagazined;
class CGrenade;
class CPoltergeist;
class ITelekineticEnemy;
struct STelekineticObject;
struct CTeleWhirlwindObject;
struct STelekineticWeaponObject;
struct STelekineticGrenadeObject;

enum class ETelekineticState : u8
{
	TS_NONE,
	TS_RAISE,
	TS_KEEP,
	TS_THROW,
};

enum ETelekineticTimings : u16
{
	KEEP_IMPULSE_UPDATE = 200,
	DELAY_AFTER_THROW = 3000,
	RAISE_MAX_TIME = 5000
};

struct STelekineticWeaponParams
{
	ITelekineticEnemy* telekinetic_enemy;

	// Угловая скорость наведения оружия на врага. Указывается в градусах/с.
	// Нужно чтобы оружие не наводилось турель-like. Хотя, вы можете это сделлать, проставив в конфигах 360 для всех сложностей.
	f32 novice_difficulty_angular_speed;
	f32 stalker_difficulty_angular_speed;
	f32 veteran_difficulty_angular_speed;
	f32 master_difficulty_angular_speed;

	// Погрешность наведения на врага, после которой можно стрелять. Указывается в градусах/с (1..180)
	// Чем ниже сложность - тем больше погрешность для начала стрельбы - тем больше будет потрачено патрон.
	// Настраивается вместе с параметрами %difficulty%_Angular_Speed, чтобы при низких уровнях сложности - оружие в случае идеального наведения на модель врага.
	// в конфиге 1 = оружие начнёт стрелять только в случае идеального наведения в центр модели врага.
	// в конфиге 180 = оружие начинает стрелять, даже когда смотрит в противоположну сторону, относительно врага.
	f32 novice_difficulty_error_angle;
	f32 stalker_difficulty_error_angle;
	f32 veteran_difficulty_error_angle;
	f32 master_difficulty_error_angle;
};

struct STelekineticObjectParams
{
	CTelekinesis* telekinesis;
	CPhysicsShellHolder* object;
	float strength; // Сила, с которой объект будет подниматься.
	float target_height; // Высота, на которую нужно поднять объект.
	u32 time_to_keep; // Время удержания объекта.
	bool rotate_object; // Крутить объект или нет. (преимущественно для CMincer)
	// Health loss of a target struck by the thrown object.
	Multiplayer::TelekineticHitFactors hit_factors;
};

struct SCollisionHitCallback : 
	public ICollisionHitCallback
{
	CPhysicsShellHolder* object;

	SCollisionHitCallback(CPhysicsShellHolder* object) : object(object)
	{
	}

	void call(IPhysicsShellHolder* ph_shell, float min_collision_speed, float max_collision_speed, float& collision_speed, float& health_loss, ICollisionDamageInfo* di) override;
};

namespace Telekinesis
{
// Hits the body a thrown object struck first. A struck player pays stamina first, and only the local player on an
// ordinary level drops items or plays the kick animation.
void ApplyImpact(CPhysicsShellHolder& Thrown, CPhysicsShellHolder& Struck, const Fvector& ThrownPosition, const Fvector& StruckPosition, const Multiplayer::TelekineticHitFactors& Factors, bool Collides);
} // namespace Telekinesis

struct STelekineticObject
{
	STelekineticObjectParams params;

	ref_sound sound_hold;
	ref_sound sound_throw;
	shared_str particle_sect;
	
	u32 time_raise_started;
	u32 time_keep_started;
	u32 time_keep_updated;
	u32 time_throw_started;

	ETelekineticState state;
	
	STelekineticObject(const STelekineticObjectParams& tele_params);
	virtual ~STelekineticObject() = default;

	virtual void set_sound(const ref_sound& snd_hold, const ref_sound& snd_throw);
	virtual void set_particle(shared_str& particles_sect);

	virtual void start_object_particles();
	virtual void stop_object_particles();

	virtual void raise(float ph_step);
	virtual void raise_update();

	virtual void prepare_keep();
	virtual void perform_keep_object(float ph_step);
	virtual void keep_update();
	virtual void release();
	virtual void throw_object(const Fvector& target, float power);
	virtual void throw_object_time(const Fvector& target, float time);
	virtual void throw_update();
	virtual void update_state();
	ICF virtual bool is_released() const { return state == ETelekineticState::TS_NONE; }
	virtual void switch_state(ETelekineticState new_state);
	ICF virtual ETelekineticState get_state() const { return state; }
	ICF virtual CPhysicsShellHolder* get_object() const { return params.object; }

	virtual bool check_height() const;
	virtual bool check_raise_time_out() const;

	virtual bool keep_time_elapsed() const;
	virtual bool throw_time_elapsed() const;

	void enable() const;

	ICF bool operator==(const CPhysicsShellHolder* obj) const
	{
		return params.object == obj;
	}

	void rotate() const;
	void update_hold_sound();

	virtual bool can_be_thrown() { return true; }
	virtual bool can_be_picked_up() { return true; }

	virtual STelekineticObject* cast_telekinetic_object() { return this; }
	virtual STelekineticWeaponObject* cast_telekinetic_weapon_object() { return nullptr; }
	virtual STelekineticGrenadeObject* cast_telekinetic_grenade_object() { return nullptr; }
	virtual CTeleWhirlwindObject* cast_whirlwind_object() { return nullptr; }
};

struct STelekineticWeaponObject : STelekineticObject
{
	using inherited = STelekineticObject;
	
	STelekineticWeaponParams weapon_params;
	CWeaponMagazined* weapon;
	float initial_weapon_condition;

	Multiplayer::TelekineticFireCycle fire_cycle;

	s8 backup_weapon_fire_mode = s8(-1);
	// The hold changed the weapon's initiator and fire mode.
	bool weapon_setup = false;

	STelekineticWeaponObject(const STelekineticWeaponParams& weapon_params, const STelekineticObjectParams& tele_params);

	void setup_local_weapon_things();
	void restore_global_weapon_things();

#ifdef DEBUG_DRAW
	void debug_draw();
#endif
	void update_auto_aim();
	bool can_shoot();
	// Starts or ends a burst once per telekinesis update: per frame on ordinary levels, per tick on map workers.
	void update_fire();
	void weapon_end_shooting();
	// The record leaves without a release, so the weapon stops and gets its own settings back.
	void abandon();

	/**
	 * @param threshold погрешность наведения в градусах, после которой можно стрелять. Указывается в градусах.
	 * По умолчанию - 10 градусов.
	 */
	bool is_enemy_tracing(float threshold = 10.f);
	void perform_keep_object(float ph_step) override;
	void keep_update() override;
	bool can_be_thrown() override;
	void release() override;
	void switch_state(ETelekineticState new_state) override;

	STelekineticWeaponObject* cast_telekinetic_weapon_object() override { return this; }
};

struct STelekineticGrenadeObject : STelekineticObject
{
	using inherited = STelekineticObject;

	ITelekineticEnemy* telekinetic_enemy;
	CGrenade* grenade;

	u32 grenade_initial_time = 0xffffffffui32;
	u32 throw_threshold = 700;
	u32 time_to_explode = 2000;

	STelekineticGrenadeObject(ITelekineticEnemy* tele_enemy, const STelekineticObjectParams& tele_params);
#ifdef DEBUG_DRAW
	void debug_draw();
#endif
	void perform_keep_object(float ph_step) override;
	void switch_state(ETelekineticState new_state) override;
	bool can_be_thrown() override;
	bool can_be_picked_up() override;

	STelekineticGrenadeObject* cast_telekinetic_grenade_object() override { return this; }
};