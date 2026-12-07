#include "StdAfx.h"
#include "controller_psy_aura.h"
#include "controller.h"
#include "../../../Actor.h"
#include "../../../Level.h"
#include "../../../CameraEffector.h"
#include "../../../ActorEffector.h"

CPPEffectorControllerAura::CPPEffectorControllerAura(const SPPInfo &ppi, u32 time_to_fade, const ref_sound &snd_left, const ref_sound &snd_right)
: inherited(ppi)
{
	m_time_to_fade			= time_to_fade;
	m_effector_state		= eStateFadeIn;
	m_time_state_started	= time();

	m_snd_left.clone		(snd_left,st_Effect,sg_SourceType);	
	m_snd_right.clone		(snd_right,st_Effect,sg_SourceType);	

#ifdef IXR_HYPESOUND
	m_snd_left.play	(Actor(), sm_2D);
	m_snd_left.set_panning(1.0, 0.0);
	m_snd_right.play	(Actor(), sm_2D);
	m_snd_right.set_panning(0.0, 1.0);
#else
	m_snd_left.play_at_pos	(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
	m_snd_right.play_at_pos	(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
#endif
}

void CPPEffectorControllerAura::switch_off()
{
	m_effector_state		= eStateFadeOut;		
	m_time_state_started	= time();
}


bool CPPEffectorControllerAura::update()
{
	// update factor
	if (m_effector_state == eStatePermanent) {
		m_factor = 1.f;
	} else {
		m_factor = float(time() - m_time_state_started) / float(m_time_to_fade);
		if (m_effector_state == eStateFadeOut) m_factor = 1 - m_factor;

		if (m_factor > 1) {
			m_effector_state	= eStatePermanent;
			m_factor			= 1.f;
		} else if (m_factor < 0) {
			if (m_snd_left.is_playing())		m_snd_left.stop();
			if (m_snd_right.is_playing())	m_snd_right.stop();
		
			return false;
		}
	}

	// start new or play again?
	if (!m_snd_left.is_playing() && !m_snd_right.is_playing() && !g_pGamePersistent->m_pMainMenu->IsActive()) 
	{
#ifdef IXR_HYPESOUND
		m_snd_left.play(Actor(), sm_2D);
		m_snd_left.set_panning(1.0, 0.0);
		m_snd_right.play(Actor(), sm_2D);
		m_snd_right.set_panning(0.0, 1.0);
#else
		m_snd_left.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
		m_snd_right.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
#endif
	} 

	if (m_snd_left.is_playing())	m_snd_left.set_volume	(m_factor);
	if (m_snd_right.is_playing())	m_snd_right.set_volume	(m_factor);

	return true;
}

//////////////////////////////////////////////////////////////////////////
//
//////////////////////////////////////////////////////////////////////////

void CControllerAura::activate()
{
	if (m_active)
		return;

	m_active = true;
	CActorAuraPostEffectsBalancer::RegisterEffect	(
		EAuraPostEffectType::Psi, 1.f, m_object->ID(), aura_radius, m_pp_section);

#ifdef IXR_HYPESOUND
	aura_sound.left.play	(Actor(), sm_2D);
	aura_sound.left.set_panning	(1.0, 0.0);
	aura_sound.right.play	(Actor(), sm_2D);
	aura_sound.right.set_panning	(0.0, 1.0);
#else
	aura_sound.left.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
	aura_sound.right.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
#endif
}

void CControllerAura::deactivate()
{
	if (!m_active)
		return;

	m_active = false;
	CActorAuraPostEffectsBalancer::UnregisterEffect	(
		EAuraPostEffectType::Psi, m_object->ID(), m_pp_section);

	if (aura_sound.left.is_playing())	aura_sound.left.stop();
	if (aura_sound.right.is_playing())	aura_sound.right.stop();
}

void CControllerAura::update_schedule()
{
	if (!m_object->g_Alive()) return;

	xr_vector<Multiplayer::ControllerAuraPresence> Players;
	if (CActor* Player = Actor())
	{
		const float Distance = Player->Position().distance_to(m_object->Position());
		UpdatePresentation(*Player, Distance);
		if (Player->g_Alive())
		{
			Players.push_back({Player->ID(), Distance});
		}
	}

	if (Level().IsStandaloneMapWorker())
	{
		xr_vector<CActor*> Survivors;
		m_object->CollectWorkerSurvivors(aura_radius, Survivors);
		for (CActor* Survivor : Survivors)
		{
			Players.push_back({Survivor->ID(), Survivor->Position().distance_to(m_object->Position())});
		}
	}

	Exposures.Measure(time(), Players, aura_radius);
}

void CControllerAura::UpdatePresentation(CActor& Player, float Distance)
{
	if ((Distance > aura_radius + m_fake_min_add_dist) && (Distance < aura_radius + m_fake_max_add_dist))
	{
		// first time? 
		if (m_time_fake_aura == 0) {
			m_time_fake_aura = time() + 5000 + Random.randI(m_time_fake_aura_delay);
			deactivate();
		} else {
			if (m_active) {
				// check to stop
				if (m_time_fake_aura < time())  {
					deactivate();
					m_time_fake_aura		= time() + 5000 + Random.randI(m_time_fake_aura_delay);
				}
			} else {
				// check to start
				if (m_time_fake_aura < time())  {
					activate();
					m_time_fake_aura		= time() + 5000 + Random.randI(m_time_fake_aura_duration);
				}
			}
		}
	} else {
		m_time_fake_aura = 0;

		if (Distance < aura_radius)
		{
			activate();
		}
		else
		{
			deactivate();
		}
	}

	CEffectorCam* ce = Player.Cameras().GetCamEffector((ECamEffectorType)effControllerAura2);
	if (m_active) {
		if(!ce) AddEffector(&Player, effControllerAura2, "effector_controller_aura2", 0.15f);
	}else{
		if(ce)
			RemoveEffector(&Player, effControllerAura2);
	}
}

void CControllerAura::UpdateHits()
{
	const Multiplayer::ControllerAuraParams Params{aura_radius, m_pmt_hit_delay, m_pmt_pp_hit_delay};
	Exposures.Advance(time(), Params, [this](u16 Id, Multiplayer::ControllerAuraPulse Pulse) {
		CObject* Object = Level().Objects.net_Find(Id);
		CActor* Target = Object ? Object->cast_actor() : nullptr;
		if (!Target)
		{
			return;
		}

		if (Pulse == Multiplayer::ControllerAuraPulse::Hit)
		{
			m_object->Hit_Psy(Target, aura_damage);
		}
		else if (Target == Actor())
		{
			AddEffector(Target, effControllerAura, "effector_controller_aura");
		}
	});
}

void CControllerAura::on_death()
{
	deactivate();
	Exposures.Reset();
}

void CControllerAura::load(const char* section)
{
	m_pp_section			= pSettings->r_string(section,"aura_effector");
	inherited::load				(*m_pp_section);
	
	aura_sound.left.create		(pSettings->r_string(section,"PsyAura_SoundLeftPath"),st_Effect,sg_SourceType);
	aura_sound.right.create		(pSettings->r_string(section,"PsyAura_SoundRightPath"),st_Effect,sg_SourceType);

	aura_radius					= READ_IF_EXISTS(pSettings,r_float,section,"PsyAura_Radius", 40.f);
	aura_damage					= READ_IF_EXISTS(pSettings,r_float,section,"PsyAura_Damage", 0.02f);

	m_time_fake_aura			= 0;

	m_time_fake_aura_duration	= READ_IF_EXISTS(pSettings,r_u32,section,"PsyAura_Fake_Duration", 3000);
	m_time_fake_aura_delay		= READ_IF_EXISTS(pSettings,r_u32,section,"PsyAura_Fake_Delay", 8000);
	m_fake_max_add_dist			= READ_IF_EXISTS(pSettings,r_float,section,"PsyAura_Fake_MaxAddDist", 90.f);
	m_fake_min_add_dist			= READ_IF_EXISTS(pSettings,r_float,section,"PsyAura_Fake_MinAddDist", 20.f);

	m_pmt_hit_delay				= READ_IF_EXISTS(pSettings,r_u32,section,"PsyAura_HitDelay", 1000);
	m_pmt_pp_hit_delay			= READ_IF_EXISTS(pSettings,r_u32,section,"PsyAura_PPHitDelay", 300);
}


