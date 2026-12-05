////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_player_inline.h
//	Created 	: 27.12.2003
//  Modified 	: 27.12.2003
//	Author		: Dmitriy Iassenev
//	Description : Sound player inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

IC	void CSoundPlayer::set_sound_mask		(u32 sound_mask)
{
	m_sound_mask						= sound_mask;
	remove_inappropriate_sounds			(m_sound_mask, PlaybackTime());
}

IC	void CSoundPlayer::remove_active_sounds	(u32 sound_mask)
{
	u32									save_sound_mask = m_sound_mask;
	set_sound_mask						(sound_mask);
	set_sound_mask						(save_sound_mask);
}

IC	const xr_vector<CSoundPlayer::CSoundSingle> &CSoundPlayer::playing_sounds() const
{
	return								(m_playing_sounds);
}

IC u32 CSoundPlayer::active_sound_count(bool only_playing) const
{
	const u64 Now = PlaybackTime();
	return static_cast<u32>(std::ranges::count_if(m_playing_sounds, [&](const CSoundSingle& Sound) {
		return IsSoundActive(Sound, Now, only_playing);
	}));
}

IC u32 CSoundPlayer::active_sound_count_script(bool only_playing) const
{
	const u64 Now = PlaybackTime();
	return static_cast<u32>(std::ranges::count_if(m_playing_sounds, [&](const CSoundSingle& Sound) {
		return Sound.m_script_sound && IsSoundActive(Sound, Now, only_playing);
	}));
}

IC	ref_sound *CSoundPlayer::CSoundCollection::add	(ESoundTypes type, const char* name) const
{
	// The caller checked that the file exists. Without a sound device (-nosound, -autotest) create leaves the sound
	// empty: keep it, so the collection still counts the sound files (scripts abort on an empty one).
	ref_sound				*temp = new ref_sound();
	temp->create			(name,st_Effect,type);
	return					(temp);
}

IC	const CSoundPlayer::SOUND_COLLECTIONS &CSoundPlayer::objects	() const
{
	return				(m_sounds);
}

IC bool CSoundPlayer::active_sound_type(u32 synchro_mask) const
{
	const u64 Now = PlaybackTime();
	return std::ranges::any_of(m_playing_sounds, [&](const CSoundSingle& Sound) {
		return Sound.m_synchro_mask == synchro_mask && IsSoundActive(Sound, Now, false);
	});
}

IC	void CSoundPlayer::sound_prefix									(const shared_str &sound_prefix)
{
	m_sound_prefix		= sound_prefix;
	if (!m_sound_prefix)
		m_sound_prefix	= "";
}

IC	const shared_str &CSoundPlayer::sound_prefix					() const
{
	return				(m_sound_prefix);
}
