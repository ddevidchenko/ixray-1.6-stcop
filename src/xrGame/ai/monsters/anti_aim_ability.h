#ifndef ANTI_AIM_ABILITY_H_INCLUDED
#define ANTI_AIM_ABILITY_H_INCLUDED

#include "ai_monster_defs.h"
#include "control_combase.h"
#include "../../Multiplayer/AntiAim.h"

class CBaseMonster;
class CActor;

class anti_aim_ability : public CControl_ComCustom<>
{
public:
	typedef						xr_delegate< void (CActor&) >	hit_callback;

private:
	typedef CControl_ComCustom<> inherited;

private:
	CBaseMonster*				m_object;

// settings
	float						m_timeout;
	xr_vector<shared_str>		m_effectors;
	float						m_freeze_time;
	Multiplayer::AntiAimDetectionParams DetectionParams;

// state
	TTime						m_last_activated_tick;
	TTime						m_animation_hit_tick;
	TTime						m_animation_end_tick;
	// The attack ends after its animation, and after the camera effector of a struck local player.
	TTime						AttackEndTick = 0;
	u32							m_effector_id;
	// The player the active attack was started at, and whether its hit tick has passed.
	std::optional<u16>			AttackTarget;
	bool						Struck = false;
	Multiplayer::AntiAimDetection Detection;

	hit_callback				m_callback;
	
public:
								anti_aim_ability		(CBaseMonster* object);
								~anti_aim_ability		();

	void						load_from_ini			(CInifile const * ini, const char* section);
	void						update_schedule			();

	void						set_callback			(hit_callback callback) { m_callback = callback; }
	void						on_monster_death		();
	// The object left the level, so a later object with its ID starts unseen.
	void						Forget					(u16 Id) { Detection.Forget(Id); }
	virtual bool				check_start_condition	(); 

private:
	// The player the monster attacks: its live enemy, which an ordinary level only takes when it is the local player.
	CActor*						Target					() const;
	bool						can_detect				(const CActor& Target) const;
	void						do_deactivate			();
	void						activate				();
	void						deactivate				();
	bool						check_update_condition	(const CActor* Target) const;
	float						calculate_angle			(const CActor& Target) const;
	void						Strike					(CActor& Target);
	void						start_camera_effector	();
};


#endif // ANTI_AIM_ABILITY_H_INCLUDED