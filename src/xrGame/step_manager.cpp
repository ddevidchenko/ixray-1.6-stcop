#include "StdAfx.h"
#include "step_manager.h"
#include "entity_alive.h"
#include "CharacterPhysicsSupport.h"
#include "../Include/xrRender/Kinematics.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "Level.h"
#include "GamePersistent.h"
#include "material_manager.h"
#include "ik/IKLimbsController.h"
#include "../xrEngine/Rain.h"

#include "CustomOutfit.h"
#include "InventoryOwner.h"
#include "ParticlesObject.h"

#ifdef	DEBUG
bool debug_step_info = false;
bool debug_step_info_load = false;
#endif

extern float psHUDStepSoundVolume;
static xr_hash_set<xr_string> s_exoVisuals;
static xr_vector<ref_sound>* s_rain_steps = nullptr;
static xr_vector<ref_sound>* s_exo_steps = nullptr;
static bool s_step_sounds_initialized = false;
static xrCriticalSection s_step_sounds_mtx;

static void InitGlobalStepSounds()
{
	if (s_step_sounds_initialized)
		return;

	xrCriticalSectionGuard guard(s_step_sounds_mtx);
	if (s_step_sounds_initialized)
		return;

	if (!s_rain_steps)
		s_rain_steps = new xr_vector<ref_sound>();
	if (!s_exo_steps)
		s_exo_steps = new xr_vector<ref_sound>();

	FS_FileSet stepRainSounds;
	FS.file_list(stepRainSounds, _game_sounds_, FS_ListFiles, R"(material\human\step\rain_*)");
	s_rain_steps->reserve(stepRainSounds.size());
	for (auto& stepRainSound : stepRainSounds)
	{
		s_rain_steps->emplace_back().create(stepRainSound.name.c_str(), st_Effect, sg_SourceType);
	}

	if (pSettings->section_exist("exo_visuals"))
	{
		FS_FileSet stepExoSounds;
		FS.file_list(stepExoSounds, _game_sounds_, FS_ListFiles, R"(exo\exo_step*)");
		s_exo_steps->reserve(stepExoSounds.size());
		for (auto& stepExoSound : stepExoSounds)
		{
			s_exo_steps->emplace_back().create(stepExoSound.name.c_str(), st_Effect, sg_SourceType);
		}

		const char* exoVisualName = nullptr;
		const char* vall = nullptr;
		for (int k = 0; pSettings->r_line("exo_visuals", k, &exoVisualName, &vall); ++k)
		{
			if (exoVisualName && exoVisualName[0])
				s_exoVisuals.insert(exoVisualName);
		}
	}

	s_step_sounds_initialized = true;
}

CStepManager::CStepManager()
{
	InitGlobalStepSounds();
}

CStepManager::~CStepManager()
{
}

DLL_Pure *CStepManager::_construct	()
{
	m_object			= smart_cast<CEntityAlive*>(this);
	VERIFY				(m_object);

	return				(m_object);
}

void CStepManager::reload(const char* section)
{
	m_legs_count		= pSettings->r_u8		(section, "LegsCount");
	const char* anim_section = pSettings->r_string	(section, "step_params");

	if (!pSettings->section_exist(anim_section))
	{
#ifdef	DEBUG
		Msg( "! no step_params section for :%s section :s", m_object->cName().c_str(), section );
#endif
		return;
	}
	VERIFY((m_legs_count>=MIN_LEGS_COUNT) && (m_legs_count<=MAX_LEGS_COUNT));

	SStepParam			param; 
	param.step[0].time = 0.1f;	// avoid warning

	const char* anim_name, *val;
	string16 cur_elem;

	IKinematicsAnimated	*skeleton_animated = m_object->Visual()->dcast_PKinematicsAnimated();

	VERIFY3(skeleton_animated, "object is not animated", m_object->cNameVisual().c_str());
#ifdef	DEBUG
		if( debug_step_info_load )
			Msg( "loading step_params for object :%s, visual: %s, section: %s, step_params section: %s  ", m_object->cName().c_str(), m_object->cNameVisual().c_str(), section, anim_section );
#endif

	for (u32 i=0; pSettings->r_line(anim_section,i,&anim_name,&val); ++i) {
		_GetItem (val,0,cur_elem);

		param.cycles = u8(atoi(cur_elem));
		R_ASSERT(param.cycles >= 1);

		for (u32 j=0;j<m_legs_count;j++) {
			_GetItem	(val,1+j*2,		cur_elem);		param.step[j].time	= float(atof(cur_elem));
			_GetItem	(val,1+j*2+1,	cur_elem);		param.step[j].power	= float(atof(cur_elem));
			VERIFY		(_valid(param.step[j].power));			
		}
		
		MotionID motion_id = skeleton_animated->ID_Cycle_Safe(anim_name);
		if (!motion_id) 
		{
#ifdef	DEBUG

			IKinematicsAnimated *KA = m_object->Visual()->dcast_PKinematicsAnimated();
			VERIFY( KA );
			
			Msg( "! (CStepManager::reload) no anim :%s object:%s, visual: %s, step_params section: %s ", anim_name, m_object->cName().c_str(), m_object->cNameVisual().c_str(), anim_section );

#endif		
			continue;
		}
#ifdef	DEBUG
		if( debug_step_info_load )
		{
			IKinematicsAnimated *KA = m_object->Visual()->dcast_PKinematicsAnimated();
			VERIFY( KA );
			std::pair<const char*,const char*> anim_name_ = KA->LL_MotionDefName_dbg( motion_id );
			Msg( "step_params loaded for object :%s, visual: %s, motion: %s, anim set: %s  ", m_object->cName().c_str(), m_object->cNameVisual().c_str(), anim_name_.first, anim_name_.second );
		}
#endif
		m_steps_map.insert(std::make_pair(motion_id, param));
	}

#ifdef	DEBUG
	if( m_steps_map.empty() )
		Msg( "! no steps info loaded for :%s, section :s, step_params section: %s ", m_object->cName().c_str(), section, anim_section );
#endif
	// reload foot bones
	for (u32 i = 0; i < MAX_LEGS_COUNT; i++) m_foot_bones[i] = BI_NONE;
	reload_foot_bones	();

	
	m_time_anim_started	= 0;
	m_blend				= nullptr;
}

void CStepManager::on_animation_start(MotionID motion_id, CBlend *blend)
{
	m_blend	= blend;
	if (!m_blend) return;

	StepVisual = m_object->Visual();
	StepPlaybackGeneration = blend->GetPlaybackGeneration();

	if (!g_dedicated_server)
	{
		if (TIKLimbsController* LimbController = m_object->GetComponent<TIKLimbsController>())
		{
			LimbController->PlayLegs(blend);
		}
	}

	m_time_anim_started = Device.dwTimeGlobal; 
	
	// искать текущую анимацию в STEPS_MAP
	STEPS_MAP_IT it = m_steps_map.find(motion_id);
	if (it == m_steps_map.end()) {
#ifdef	DEBUG
		if( debug_step_info )
		{
			IKinematicsAnimated *KA = m_object->Visual()->dcast_PKinematicsAnimated();
			VERIFY( KA );
			std::pair<const char*,const char*> anim_name = KA->LL_MotionDefName_dbg( motion_id );
			Msg( "! no step_params found for object :%s, visual: %s, motion: %s, anim set: %s  ", m_object->cName().c_str(), m_object->cNameVisual().c_str(), anim_name.first, anim_name.second );
		}
#endif
		m_step_info.disable = true;
		return;
	}

	m_step_info.disable		= false;
	m_step_info.params		= it->second;
	m_step_info.cur_cycle	= 1;					// all cycles are 1-based

	for (u32 i=0; i<m_legs_count; i++) {
		m_step_info.activity[i].handled	= false;
		m_step_info.activity[i].cycle	= m_step_info.cur_cycle;
	}


	VERIFY					(m_blend);
}


void CStepManager::update(bool b_hud_view)
{
	PROF_EVENT("Step Manager")

	if (WorkerOwnsAnimationTracks)	return;
	if (m_step_info.disable)	return;
	if (!m_blend)				return;

	float dist_sqr = m_object->Position().distance_to_sqr(Device.vCameraPosition);
	bool b_play = dist_sqr < 400.0f; //20m

	// получить параметры шага
	SStepParam	&step		= m_step_info.params;
	u32		cur_time		= Device.dwTimeGlobal;

	// время одного цикла анимации
	float cycle_anim_time	= get_blend_time() / step.cycles;
	
	// пройти по всем ногам и проверить время
	SGameMtlPair* mtl_pair = 0;
	bool	material_picked = false;

	for (u32 i=0; i<m_legs_count; i++) 
	{

		// если событие уже обработано для этой ноги, то skip
		if (m_step_info.activity[i].handled && (m_step_info.activity[i].cycle == m_step_info.cur_cycle)) 
			continue;

		// вычислить смещённое время шага в соответствии с параметрами анимации ходьбы
		u32 offset_time = m_time_anim_started + u32(1000 * (cycle_anim_time * (m_step_info.cur_cycle-1) + cycle_anim_time * step.step[i].time));
		if (offset_time <= cur_time)
		{

			if( !material_picked )
			{
				mtl_pair		= m_object->material().get_current_pair();

				material_picked = true;
			}

			if ( !mtl_pair )
							break;

			EmitFootstep(*mtl_pair, i, step.step[i].power, b_hud_view,
				b_play ? StepFeedback::SoundAndParticles : StepFeedback::Silent);

			// обновить поле handle
			m_step_info.activity[i].handled	= true;
			m_step_info.activity[i].cycle	= m_step_info.cur_cycle;
		}
	}

	// определить текущий цикл
	if (m_step_info.cur_cycle < step.cycles)
		m_step_info.cur_cycle = 1 + u8(float(cur_time - m_time_anim_started) / (1000.f * cycle_anim_time));

	// если анимация циклическая...
	u32 time_anim_end = m_time_anim_started + u32(get_blend_time() * 1000);		// время завершения работы анимации
	if (!m_blend->stop_at_end && (time_anim_end < cur_time)) {
		
		m_time_anim_started		= time_anim_end;
		m_step_info.cur_cycle	= 1;

		for (u32 i=0; i<m_legs_count; i++) {
			m_step_info.activity[i].handled	= false;
			m_step_info.activity[i].cycle	= m_step_info.cur_cycle;
		}
	}
}

void CStepManager::SetWorkerAnimationTrackPlayback(bool Enabled)
{
	if (!Enabled && !WorkerOwnsAnimationTracks)
	{
		return;
	}

	ClearWorkerFootsteps();
	WorkerOwnsAnimationTracks = Enabled;
	if (auto* Tracks = m_object->Visual() ? m_object->Visual()->dcast_PKinematicsAnimated() : nullptr)
	{
		Tracks->SetFixedTrackPlayback(Enabled, Device.dwTimeGlobal);
	}
}

bool CStepManager::AdvanceWorkerAnimationTracks(u64 Tick, float Seconds)
{
	auto* Model = m_object->Visual();
	auto* Tracks = Model ? Model->dcast_PKinematicsAnimated() : nullptr;
	const auto Before = SampleWorkerStepTrack();
	if (!Tracks || !Tracks->AdvanceFixedTracks(Tick, Seconds) || m_object->Visual() != Model)
	{
		return false;
	}

	CaptureWorkerFootsteps(Before);
	return true;
}

CStepManager::WorkerStepSample CStepManager::SampleWorkerStepTrack() const
{
	if (!m_blend || m_step_info.disable || StepVisual != m_object->Visual() ||
		m_blend->GetPlaybackGeneration() != StepPlaybackGeneration ||
		m_blend->blend_state() != CBlend::eAccrue || !m_blend->playing || !(m_blend->speed > 0.f))
	{
		return {};
	}
	return {m_blend, {StepPlaybackGeneration, m_blend->GetForwardLoops(), m_blend->timeCurrent}};
}

void CStepManager::CaptureWorkerFootsteps(WorkerStepSample Before)
{
	PendingWorkerFootsteps.clear();
	if (!Before.Blend || Before.Blend != m_blend || StepVisual != m_object->Visual() || m_step_info.disable ||
		m_blend->GetPlaybackGeneration() != Before.Start.Playback || !(m_blend->speed > 0.f))
	{
		return;
	}

	static_assert(MAX_LEGS_COUNT == Multiplayer::WorkerFootstepMaxLegs);
	xr_array<Multiplayer::WorkerFootstepMarker, MAX_LEGS_COUNT> Markers{};
	const u32 Legs = std::min<u32>(m_legs_count, MAX_LEGS_COUNT);
	for (u32 Foot = 0; Foot < Legs; ++Foot)
	{
		const auto& Step = m_step_info.params.step[Foot];
		Markers[Foot] = {Foot, Step.time, Step.power};
	}

	Multiplayer::CollectWorkerFootsteps(Before.Start,
		{m_blend->GetPlaybackGeneration(), m_blend->GetForwardLoops(), m_blend->timeCurrent},
		m_blend->timeTotal - END_EPS, m_step_info.params.cycles, {Markers.data(), Legs},
		[this](const auto& Marker) { PendingWorkerFootsteps.push_back(Marker); });
}

void CStepManager::ProcessWorkerFootsteps()
{
	if (PendingWorkerFootsteps.empty())
	{
		return;
	}

	xr_vector<Multiplayer::WorkerFootstepMarker> Steps;
	Steps.swap(PendingWorkerFootsteps);
	const auto* Physics = m_object->character_physics_support();
	if (!Physics || !Physics->movement()->CharacterExist())
	{
		return;
	}

	auto* Material = m_object->material().get_current_pair();
	if (!Material)
	{
		return;
	}

	const auto* Visual = m_object->Visual();
	for (const auto& Step : Steps)
	{
		if (m_object->Visual() != Visual || m_object->getDestroy() || m_object->object_removed() || !m_object->g_Alive())
		{
			break;
		}
		EmitFootstep(*Material, Step.Foot, Step.Power, false, StepFeedback::Sound);
	}
}

void CStepManager::ClearWorkerFootsteps()
{
	StepVisual = nullptr;
	m_blend = nullptr;
	PendingWorkerFootsteps.clear();
}

void CStepManager::EmitFootstep(SGameMtlPair& Material, u32 Foot, float Power, bool HudView, StepFeedback Feedback)
{
	const bool Play = Feedback != StepFeedback::Silent;
	if (Play && is_on_ground())
	{
		m_step_sound.play_next(&Material, m_object, Power, HudView);
		PlayRainStep(HudView);
		PlayExoStep(HudView);
	}

	if (auto* Object = m_object->cast_game_object())
	{
		Object->FootStepCallback(Power, Play, is_on_ground(), HudView);
	}

	if (Feedback == StepFeedback::SoundAndParticles && !Material.CollideParticles.empty())
	{
		const char* Name = *Material.CollideParticles[::Random.randI(0, static_cast<u32>(Material.CollideParticles.size()))];
		auto Effect = Particles::Details::Create(Name, true);

		Fmatrix Pose;
		Pose.k.set(0.f, 1.f, 0.f);
		Fvector::generate_orthonormal_basis(Pose.k, Pose.j, Pose.i);
		Pose.c.set(get_foot_position(static_cast<ELegType>(Foot)));
		Effect->UpdateParent(Pose, Fvector().set(0.f, 0.f, 0.f));
		GamePersistent().ps_needtoplay.push_back(Effect);
	}

	event_on_step();
}

//////////////////////////////////////////////////////////////////////////
// Function for foot processing
//////////////////////////////////////////////////////////////////////////
Fvector	CStepManager::get_foot_position(ELegType leg_type)
{
	R_ASSERT2(m_foot_bones[leg_type] != BI_NONE, "foot bone had not been set");

	IKinematics* pK = PKinematics(m_object->Visual());
	const Fmatrix& bone_transform = pK->LL_GetBoneInstance(m_foot_bones[leg_type]).mTransform;

	Fmatrix global_transform;
	global_transform.mul_43(m_object->XFORM(), bone_transform);

	return global_transform.c;
}

void CStepManager::load_foot_bones(CInifile::Sect& data)
{
	for (CInifile::SectCIt I = data.Data.begin(); I != data.Data.end(); ++I)
	{
		const CInifile::Item& item = *I;

		u16 index = PKinematics(m_object->Visual())->LL_BoneID(*item.second);
		R_ASSERT3(index != BI_NONE, "foot bone not found", *item.second);

		if (xr_strcmp(*item.first, "front_left") == 0) 
		{
			m_foot_bones[eFrontLeft] = index;
		}
		else if (xr_strcmp(*item.first, "front_right") == 0)
		{
			m_foot_bones[eFrontRight] = index;
		}
		else if (xr_strcmp(*item.first, "back_right") == 0)
		{
			m_foot_bones[eBackRight] = index;
		}
		else if (xr_strcmp(*item.first, "back_left") == 0)
		{
			m_foot_bones[eBackLeft] = index;
		}
	}
}

void CStepManager::reload_foot_bones()
{
	CInifile* ini = PKinematics(m_object->Visual())->LL_UserData();

	if (ini && ini->section_exist("foot_bones"))
	{
		load_foot_bones(ini->r_section("foot_bones"));
	}
	else if (pSettings->line_exist(*m_object->cNameSect(), "foot_bones"))
		load_foot_bones(pSettings->r_section(pSettings->r_string(*m_object->cNameSect(), "foot_bones")));
	else if (!Device.IsEditorMode())
		R_ASSERT2(false, "section [foot_bones] not found in monster user_data");
	else
		return;

	// проверка на соответсвие
	int count = 0;
	for (u32 i = 0; i < MAX_LEGS_COUNT; i++) 
		if (m_foot_bones[i] != BI_NONE) count++;

	VERIFY(count == m_legs_count);
}

float CStepManager::get_blend_time()
{
	return 	(m_blend->timeTotal / m_blend->speed);
}

void CStepManager::material_sound::play_next(SGameMtlPair* mtl_pair, CEntityAlive* object, float volume, bool b_hud_mode)
{
	if (mtl_pair->StepSounds.empty() ) 
		return;

	Fvector sound_pos	= object->Position();
	sound_pos.y			+= 0.5;

	if( last_mtl_pair!= mtl_pair || m_last_step_sound_played == u8(-1) )
	{
		m_last_step_sound_played	= u8( Random.randI(mtl_pair->StepSounds.size()) );
		last_mtl_pair				= mtl_pair; 
	} else 
	{
		
		u8 new_played = u8 ( ( m_last_step_sound_played + 1 +  Random.randI(mtl_pair->StepSounds.size()-1) ) % mtl_pair->StepSounds.size() );
	
		m_last_step_sound_played = new_played;
	}

	float vol = (b_hud_mode)? volume*psHUDStepSoundVolume : volume;
	if(b_hud_mode)
		sound_pos.set(0,0,0);

	mtl_pair->StepSounds[m_last_step_sound_played].play_no_feedback(object, 
																	b_hud_mode? sm_2D:0, 
																	0, 
																	&sound_pos, 
																	&vol );
}

void CStepManager::PlayRainStep(const bool bHudView)
{
	if (!s_rain_steps || s_rain_steps->empty())
	{
		return;
	}

	float rainVolume = g_pGamePersistent->Environment().eff_Rain->GetRainVolume();
	if (rainVolume <= 0.1f)
	{
		return;
	}

	Fvector pos = m_object->Position();
	if (bHudView)
	{
		pos = zero_vel;
	}
	const int count = (int)s_rain_steps->size();
	(*s_rain_steps)[Random.randI(count)].play_no_feedback(m_object, bHudView ? sm_2D : 0, 0, &pos, &rainVolume);
}

void CStepManager::PlayExoStep(const bool bHudView)
{
	if (!is_exo || !s_exo_steps || s_exo_steps->empty())
	{
		return;
	}

	Fvector pos = m_object->Position();
	if (bHudView)
	{
		pos = zero_vel;
	}

	float vol = Random.randF(2.2f, 2.8f);

	const int count = (int)s_exo_steps->size();
	(*s_exo_steps)[Random.randI(count)].play_no_feedback(m_object, bHudView ? sm_2D : 0, 0, &pos, &vol);
}

void CStepManager::CheckExo()
{
	if (s_exoVisuals.empty())
	{
		return;
	}

	if (m_object == nullptr)
	{
		return;
	}

	const char* vis = m_object->cNameVisual().c_str();
	if (vis == nullptr || vis[0] == '\0')
	{
		return;
	}

	xr_string visual(vis);

	constexpr xr_string_view ext = ".ogf";
	if (visual.ends_with(ext))
	{
		visual.erase(visual.size() - ext.size());
	}

	is_exo = s_exoVisuals.contains(visual);
}