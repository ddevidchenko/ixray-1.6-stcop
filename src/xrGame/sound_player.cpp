////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_player.cpp
//	Created 	: 27.12.2003
//  Modified 	: 27.12.2003
//	Author		: Dmitriy Iassenev
//	Description : Sound player
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "sound_player.h"
#include "../xrScripts/script_engine.h"
#include "ai/stalker/ai_stalker_space.h"
#include "ai_space.h"
#include "../xrEngine/xr_object.h"
#include "../xrEngine/bone.h"
#include "../Include/xrRender/Kinematics.h"
#include "sound_collection_storage.h"
#include "object_broker.h"
#include "Level.h"
#include "xrServer.h"

CSoundPlayer::CSoundPlayer			(CObject *object)
{
	VERIFY							(object);
	m_object						= object;
	seed							(u32(CPU::QPC() & 0xffffffff));
	m_sound_prefix					= "";
}

CSoundPlayer::~CSoundPlayer			()
{
	clear							();
}

void CSoundPlayer::clear()
{
	m_sounds.clear();
	m_playing_sounds.clear();
	m_sound_mask = 0;
}

void CSoundPlayer::reinit			()
{
}

void CSoundPlayer::reload			(const char* section)
{
	VERIFY							(m_playing_sounds.empty());
	clear							();
	m_sound_prefix					= "";
}

void CSoundPlayer::unload()
{
	m_playing_sounds.clear();
}

u32 CSoundPlayer::add				(const char* prefix, u32 max_count, ESoundTypes type, u32 priority, u32 mask, u32 internal_type, const char* bone_name, CSound_UserDataPtr data, bool isScripted)
{
	SOUND_COLLECTIONS::iterator		I = m_sounds.find(internal_type);
	if (m_sounds.end() != I)
		return						(0);

	CSoundCollectionParamsFull			sound_params;
	sound_params.m_priority				= priority;
	sound_params.m_synchro_mask			= mask;
	sound_params.m_bone_name			= bone_name;
	sound_params.m_sound_prefix			= prefix;
	sound_params.m_sound_player_prefix	= m_sound_prefix;
	sound_params.m_max_count			= max_count;
	sound_params.m_type					= type;
	sound_params.m_data					= data;
	sound_params.m_script_sound			= isScripted;

	typedef CSoundCollectionStorage::SOUND_COLLECTION_PAIR	SOUND_COLLECTION_PAIR;
	const SOUND_COLLECTION_PAIR			&pair = sound_collection_storage().object(sound_params);
	VERIFY								(pair.first == (CSoundCollectionParams&)sound_params);
	VERIFY								(pair.second);
	m_sounds.insert						(std::make_pair(internal_type,std::make_pair(sound_params,pair.second)));
	return								(u32)(pair.second->m_sounds.size());
}

void CSoundPlayer::remove			(u32 internal_type)
{
	SOUND_COLLECTIONS::iterator		I = m_sounds.find(internal_type);
	VERIFY							(m_sounds.end() != I);
	m_sounds.erase					(I);
}

bool CSoundPlayer::CanPlaySound(const CSoundParams& Requested, u64 Now) const
{
	if (Requested.m_synchro_mask & m_sound_mask)
	{
		return false;
	}

	return std::ranges::none_of(m_playing_sounds, [&](const CSoundSingle& Sound) {
		return (Sound.m_synchro_mask & Requested.m_synchro_mask) && Sound.m_priority <= Requested.m_priority &&
			(!WorkerPlayback || !Sound.Timing.WorkerExpired(Now));
	});
}

u64 CSoundPlayer::PlaybackTime() const
{
	if (!WorkerPlayback)
	{
		return Device.dwTimeGlobal;
	}

	const auto* Server = Level().Server;
	return WorkerClock.Now(Server ? Server->WorkerTickAuthority() : nullptr);
}

bool CSoundPlayer::IsSoundActive(const CSoundSingle& Sound, u64 Now, bool OnlyPlaying) const
{
	if (OnlyPlaying)
	{
		return Sound.m_sound->is_playing();
	}

	if (WorkerPlayback)
	{
		return Sound.Timing.EarliestStart <= Now && !Sound.Timing.WorkerExpired(Now);
	}

	return Sound.m_sound->is_playing() || Sound.Timing.EarliestStart <= Now;
}

void CSoundPlayer::SetWorkerPlayback(bool Enabled)
{
	if (WorkerPlayback == Enabled)
	{
		return;
	}

	m_playing_sounds.clear();
	WorkerPlayback = Enabled;
	WorkerClock = {};
}

void CSoundPlayer::update(float)
{
	PROF_EVENT("Sound Player")
	if (!WorkerPlayback)
	{
		const auto Now = PlaybackTime();
		remove_inappropriate_sounds(m_sound_mask, Now);
		update_playing_sounds(Now);
	}
}

void CSoundPlayer::UpdateWorkerPlayback(const Multiplayer::AuthoritativeMap& Authority, u64 Tick)
{
	PROF_EVENT("Worker Sound Player")
	if (!WorkerPlayback)
	{
		return;
	}

	if (const auto Now = WorkerClock.AdvancePose(Authority, Tick))
	{
		remove_inappropriate_sounds(m_sound_mask, *Now);
		update_playing_sounds(*Now);
	}
}

void CSoundPlayer::remove_inappropriate_sounds(u32 sound_mask, u64 Now)
{
	std::erase_if(m_playing_sounds, [&](const CSoundSingle& Sound) {
		VERIFY(Sound.m_sound);
		const bool Expired = WorkerPlayback ? Sound.Timing.WorkerExpired(Now)
			: (!Sound.m_sound->is_playing() && Sound.Timing.RetireAt <= Now);
		return (Sound.m_synchro_mask & sound_mask) || Expired;
	});
}

void CSoundPlayer::update_playing_sounds(u64 Now)
{
	for (auto& Sound : m_playing_sounds)
	{
		if (Sound.m_sound->is_playing())
		{
			Sound.m_sound->set_position(compute_sound_point(Sound));
		}
		else if (WorkerPlayback ? Sound.Timing.StartOnWorker(Now) : Sound.Timing.Due(Now))
		{
			Sound.play_at_pos(m_object, compute_sound_point(Sound));
		}
	}
}

bool CSoundPlayer::need_bone_data() const
{
	const auto Now = PlaybackTime();
	return std::ranges::any_of(m_playing_sounds, [&](const CSoundSingle& Sound) {
		return Sound.m_sound->is_playing() || Sound.Timing.Due(Now);
	});
}

void CSoundPlayer::play				(u32 internal_type, u32 max_start_time, u32 min_start_time, u32 max_stop_time, u32 min_stop_time, u32 id)
{
	const auto I = m_sounds.find(internal_type);
	if (I == m_sounds.end())
	{
#ifdef DEBUG
		ai().script_engine().script_log(eLuaMessageTypeMessage, "Can't find sound with internal type %d (sound_script = %d)",
			internal_type, StalkerSpace::eStalkerSoundScript);
#endif
		return;
	}

	const auto Now = PlaybackTime();
	const auto& sound = I->second.first;
	if (!CanPlaySound(sound, Now))
	{
		return;
	}
	if ((*I).second.second->m_sounds.empty()) {
#ifdef DEBUG
		Msg						("- There are no sounds in sound collection \"%s\" with internal type %d (sound_script = %d)",*sound.m_sound_prefix,internal_type,StalkerSpace::eStalkerSoundScript);
#endif
		return;
	}

	remove_inappropriate_sounds(sound.m_synchro_mask, Now);

	CSoundSingle				sound_single;
	static_cast<CSoundParams&>(sound_single) = sound;
	if (!WorkerPlayback)
	{
		sound_single.m_bone_id = smart_cast<IKinematics*>(m_object->Visual())->LL_BoneID(sound.m_bone_name);
		R_ASSERT(sound_single.m_bone_id != BI_NONE);
	}

	sound_single.m_sound.reset(new ref_sound());
	sound_single.m_sound->clone	(
		(*I).second.second->random(id),
		st_Effect,
		sg_SourceType
	);

	// No sound device: the collection holds empty sounds
	if (!sound_single.m_sound->_p)
	{
		return;
	}

	sound_single.m_sound->_p->g_object		= m_object;
	sound_single.m_sound->_p->g_userdata	= (*I).second.first.m_data;

	VERIFY						(max_start_time >= min_start_time);
	VERIFY						(max_stop_time >= min_stop_time);
	u32							random_time = 0;
	
	if (max_start_time)
		random_time				= (max_start_time > min_start_time) ? random(max_start_time - min_start_time) + min_start_time : max_start_time;

	const u64 Start = Now + random_time;
	sound_single.Timing.EarliestStart = WorkerPlayback ? Start : static_cast<u32>(Start);
	
	random_time					= 0;
	if (max_stop_time)
		random_time				= (max_stop_time > min_stop_time) ? random(max_stop_time - min_stop_time) + min_stop_time : max_stop_time;

	const u64 Stop = sound_single.Timing.EarliestStart + iFloor(sound_single.m_sound->get_length_sec() * 1000.f) + random_time;
	sound_single.Timing.RetireAt = WorkerPlayback ? Stop : static_cast<u32>(Stop);
	m_playing_sounds.push_back(std::move(sound_single));

	if (!WorkerPlayback && m_playing_sounds.back().Timing.Due(Now))
	{
		m_playing_sounds.back().play_at_pos(m_object, compute_sound_point(m_playing_sounds.back()));
	}
}

IC	Fvector CSoundPlayer::compute_sound_point(const CSoundSingle &sound)
{
	if (WorkerPlayback)
	{
		auto* Bones = PKinematics(m_object->Visual());
		const u16 Bone = Bones ? Bones->LL_BoneID(sound.m_bone_name) : BI_NONE;
		if (Bone == BI_NONE || Bone >= Bones->LL_BoneCount())
		{
			return m_object->Position();
		}
		Fvector Position;
		Bones->LL_GetBoneWorldPosition(Bone, m_object->XFORM(), Position);
		return Position;
	}

	Fmatrix						l_tMatrix;
	l_tMatrix.mul_43			(m_object->XFORM(),smart_cast<IKinematics*>(m_object->Visual())->LL_GetBoneInstance(sound.m_bone_id).mTransform);
	return						(l_tMatrix.c);
}

CSoundPlayer::CSoundCollection::CSoundCollection	(const CSoundCollectionParams &params)
{
	m_last_sound_id						= u32(-1);

	seed								(u32(CPU::QPC() & 0xffffffff));
	m_sounds.clear						();
	for (int j=0, N = _GetItemCount(*params.m_sound_prefix); j<N; ++j) {
		string_path						fn, s, temp;
		_GetItem						(*params.m_sound_prefix,j,temp);
		xr_strconcat(s,*params.m_sound_player_prefix,temp);
		if (FS.exist(fn,_game_sounds_,s,".ogg")) {
			ref_sound					*temp_ = add(params.m_type,s);
			if (temp_)
				m_sounds.push_back		(temp_);
		}
		for (u32 i=0; i<params.m_max_count; ++i){
			string256					name;
			xr_sprintf						(name,"%s%d",s,i);
			if (FS.exist(fn,_game_sounds_,name,".ogg")) {
				ref_sound				*temp_ = add(params.m_type,name);
				if (temp_)
					m_sounds.push_back	(temp_);
			}
		}
	}
#ifdef DEBUG
	if (m_sounds.empty())
		Msg								("- There are no sounds with prefix %s",*params.m_sound_prefix);
#endif
}

CSoundPlayer::CSoundCollection::~CSoundCollection	()
{
#ifdef DEBUG
	xr_vector<ref_sound*>::iterator	I = m_sounds.begin();
	xr_vector<ref_sound*>::iterator	E = m_sounds.end();
	for ( ; I != E; ++I) {
		VERIFY						(*I);
		VERIFY						(!(*I)->is_playing());
	}
#endif
	delete_data						(m_sounds);
}

const ref_sound &CSoundPlayer::CSoundCollection::random	(const u32 &id)
{
	VERIFY					(!m_sounds.empty());

	if (id != u32(-1)) {
		m_last_sound_id		= id;
		VERIFY				(id < m_sounds.size());
		return				(*m_sounds[id]);
	}

	if (m_sounds.size() <= 2) {
		m_last_sound_id		= CRandom32::random((u32)m_sounds.size());
		return				(*m_sounds[m_last_sound_id]);
	}
	
	u32						result;
	do {
		result				= CRandom32::random((u32)m_sounds.size());
	}
	while (result == m_last_sound_id);

	m_last_sound_id			= result;
	return					(*m_sounds[result]);
}
