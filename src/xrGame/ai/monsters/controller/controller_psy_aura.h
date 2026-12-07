#pragma once
////////////////////////////////////////////////////////////////////////
// Effector controlling class
////////////////////////////////////////////////////////////////////////
#include "../../../pp_effector_custom.h"
#include "../../../CActorAuraPostEffectsBalancer.h"
#include "../../../Multiplayer/ControllerAura.h"

class CController;

struct SAuraSound {
	ref_sound	left;
	ref_sound	right;
};


class CPPEffectorControllerAura : public CPPEffectorCustom {
	typedef CPPEffectorCustom inherited;

	enum {eStateFadeIn, eStateFadeOut, eStatePermanent} m_effector_state;

	u32				m_time_state_started;
	u32				m_time_to_fade;
	
	ref_sound		m_snd_left;
	ref_sound		m_snd_right;

public:
					CPPEffectorControllerAura	(const SPPInfo &ppi, u32 time_to_fade, const ref_sound &snd_left, const ref_sound &snd_right);
	virtual bool	update						();
	void			switch_off					();
};

class CControllerAura : public CPPEffectorCustomController<CPPEffectorControllerAura>{
	typedef CPPEffectorCustomController<CPPEffectorControllerAura> inherited;

	CController			*m_object;
	u32					m_time_last_update;

	SAuraSound			aura_sound;

	float				aura_radius;
	float				aura_damage;

	u32					m_time_fake_aura;


	u32					m_time_fake_aura_duration;
	u32					m_time_fake_aura_delay;
	float				m_fake_max_add_dist;
	float				m_fake_min_add_dist;

	bool				m_active;
	shared_str			m_pp_section;

	u32					m_pmt_hit_delay;
	u32					m_pmt_pp_hit_delay;

	Multiplayer::ControllerAuraExposures Exposures;

public:
					CControllerAura			(CController *monster) : m_object(monster), m_active(false){}
	virtual void	load					(const char* section);

			void	on_death				();
	// Measures the players inside the aura on a scheduled turn and updates the local player's presentation.
			void	update_schedule			();
	// Moves each exposed player's cycle: per frame on ordinary levels, and in the worker control pass.
			void	UpdateHits				();

private:
	// The aura's sounds and screen effects for the local player, including the fake aura further out.
			void	UpdatePresentation		(CActor& Player, float Distance);
			void	activate				();
			void	deactivate				();
};


