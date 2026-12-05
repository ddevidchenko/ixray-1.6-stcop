#pragma once

#include "Sound.h"
#include "WorkerSoundTimeline.h"

class CSoundRender_Core;

class CWorkerSoundEmitter final : public CSound_emitter
{
public:
	CWorkerSoundEmitter(CSoundRender_Core& Sound, const ref_sound_data_ptr& Data, const u64& SimulationTime, bool Looped, float Delay);
	~CWorkerSoundEmitter() override;

	void Restart(bool Looped, float Delay);
	void Advance();
	void ReleaseObject(CObject* Object);
	[[nodiscard]] bool Active() const { return !!Source; }

	bool is_2D() override { return TwoDimensional; }
	void switch_to_2D() override { TwoDimensional = true; }
	void switch_to_Intro() override { switch_to_2D(); }
	void switch_to_3D() override { TwoDimensional = false; }
	void set_position(const Fvector& Position) override;
	void set_frequency(float Frequency) override { Params.freq = Frequency; }
	void set_range(float Min, float Max) override;
	void set_volume(float Volume) override;
	void set_base_volume(float Volume) override { Params.base_volume = Volume; }
	void set_priority(float) override {}
	void stop(bool Deferred) override;
	CSound_params get_params() override { return Params; }
	u32 play_time() override;
	void SetBaseVolumeScale(float Scale) override;

private:
	CSoundRender_Core& Sound;
	ref_sound_data_ptr Source;
	const u64& Clock;
	WorkerSoundTimeline Timeline;
	CSound_params Params{};
	bool TwoDimensional = false;
};

