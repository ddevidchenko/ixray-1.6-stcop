#include "stdafx.h"

#include "WorkerSoundEmitter.h"
#include "SoundRender_Core.h"
#include "SoundRender_Source.h"

#include <cmath>
#include <limits>

namespace
{
u64 SoundMilliseconds(float Seconds)
{
	if (!std::isfinite(Seconds) || Seconds <= 0.f)
	{
		return 0;
	}
	const float Milliseconds = std::ceil(Seconds * 1000.f);
	constexpr u64 MaxTime = (std::numeric_limits<u64>::max)();
	return Milliseconds >= static_cast<float>(MaxTime) ? MaxTime : static_cast<u64>(Milliseconds);
}
}

CWorkerSoundEmitter::CWorkerSoundEmitter(CSoundRender_Core& SoundCore, const ref_sound_data_ptr& Data,
	const u64& SimulationTime, bool Looped, float Delay)
	: Sound(SoundCore), Source(Data), Clock(SimulationTime)
{
	const auto& Asset = static_cast<const CSoundRender_Source&>(*Source->handle);
	Params.position.set(0, 0, 0);
	Params.min_distance = Asset.m_fMinDist;
	Params.max_distance = Asset.m_fMaxDist;
	Params.max_ai_distance = Asset.m_fMaxAIDist;
	Params.base_volume = Asset.m_fBaseVolume;
	Params.freq = 1.f;
	Params.volume = 1.f;
	Restart(Looped, Delay);
}

CWorkerSoundEmitter::~CWorkerSoundEmitter()
{
	stop(false);
}

void CWorkerSoundEmitter::Restart(bool Looped, float Delay)
{
	Sound.CancelSoundEvents(Source);
	TwoDimensional = false;
	Timeline.Restart(Clock, SoundMilliseconds(Delay), Looped);
}

void CWorkerSoundEmitter::Advance()
{
	if (!Source)
	{
		return;
	}

	switch (Timeline.Advance(Clock, SoundMilliseconds(Source->get_length_sec())))
	{
	case WorkerSoundPlaybackEvent::Pulse:
		Sound.QueueSoundEvent(Source, Params);
		break;
	case WorkerSoundPlaybackEvent::Finished:
		stop(false);
		break;
	case WorkerSoundPlaybackEvent::None:
		break;
	}
}

void CWorkerSoundEmitter::ReleaseObject(CObject* Object)
{
	if (Source && Source->g_object == Object)
	{
		Source->g_object = nullptr;
		stop(false);
	}
}

void CWorkerSoundEmitter::set_position(const Fvector& Position)
{
	if (_valid(Position))
	{
		Params.position = Position;
	}
}

void CWorkerSoundEmitter::set_range(float Min, float Max)
{
	Params.min_distance = Min;
	Params.max_distance = Max;
}

void CWorkerSoundEmitter::set_volume(float Volume)
{
	Params.volume = _valid(Volume) ? Volume : 0.f;
}

void CWorkerSoundEmitter::stop(bool)
{
	if (Source)
	{
		Sound.CancelSoundEvents(Source);
		Source->feedback = nullptr;
		Source = {};
	}
	Timeline.Stop();
}

u32 CWorkerSoundEmitter::play_time()
{
	return static_cast<u32>(Timeline.Elapsed(Clock));
}

void CWorkerSoundEmitter::SetBaseVolumeScale(float Scale)
{
	Params.base_volume = static_cast<const CSoundRender_Source&>(*Source->handle).m_fBaseVolume * Scale;
}

