#pragma once
#include "step_manager_defs.h"
#include "Multiplayer/WorkerFootsteps.h"

class CEntityAlive;
class CBlend;
class IRenderVisual;
struct SGameMtlPair;
class CStepManager {
	u8					m_legs_count = {};

	STEPS_MAP			m_steps_map = {};
	SStepInfo			m_step_info = {};

	CEntityAlive		*m_object = nullptr;

	u16					m_foot_bones[MAX_LEGS_COUNT] = {};
	CBlend*				m_blend = nullptr;
	const IRenderVisual* StepVisual = nullptr;
	u32 StepPlaybackGeneration = 0;
	xr_vector<Multiplayer::WorkerFootstepMarker> PendingWorkerFootsteps;
	bool WorkerOwnsAnimationTracks = false;
	struct material_sound
	{
		u8				m_last_step_sound_played;
		SGameMtlPair*	last_mtl_pair;
						material_sound		():m_last_step_sound_played(u8(-1)), last_mtl_pair(0){}
		void			play_next			(SGameMtlPair* mtl_pair, CEntityAlive* object, float volume, bool b_hud_mode);
	} m_step_sound;

	u32					m_time_anim_started = {};
	bool				is_exo = false;
public: 
						CStepManager			();
	virtual				~CStepManager			();

	// init on construction
	virtual DLL_Pure	*_construct				();
	virtual	void		reload					(const char* section);
	
	// call on set animation
			void		on_animation_start		(MotionID motion_id, CBlend *blend);
	// call on updateCL
			void		update					(bool b_hud_view);
	
	// process event
	virtual	void		event_on_step			() {}

	void PlayRainStep(const bool bHudView);
	void PlayExoStep(const bool bHudView);
	void CheckExo();
protected:
	// A map worker advances the tracks on its fixed ticks and owns the footsteps they cross, so frame updates leave both.
	void SetWorkerAnimationTrackPlayback(bool Enabled);
	[[nodiscard]] bool OwnsWorkerAnimationTracks() const noexcept { return WorkerOwnsAnimationTracks; }
	// Advances the tracks by one tick and captures the footsteps they crossed. False if the tracks did not advance.
	[[nodiscard]] bool AdvanceWorkerAnimationTracks(u64 Tick, float Seconds);
	void ProcessWorkerFootsteps();

			Fvector		get_foot_position		(ELegType leg_type);
	virtual bool		is_on_ground			()						{return true;}
private:
	struct WorkerStepSample
	{
		const CBlend* Blend = nullptr;
		Multiplayer::WorkerFootstepTrackPosition Start{};
	};

	[[nodiscard]] WorkerStepSample SampleWorkerStepTrack() const;
	void CaptureWorkerFootsteps(WorkerStepSample Before);
	void ClearWorkerFootsteps();

	enum class StepFeedback { Silent, Sound, SoundAndParticles };
	void EmitFootstep(SGameMtlPair& Material, u32 Foot, float Power, bool HudView, StepFeedback Feedback);

			void		reload_foot_bones		();
			void		load_foot_bones			(CInifile::Sect &data);
			
			float		get_blend_time			();
};
