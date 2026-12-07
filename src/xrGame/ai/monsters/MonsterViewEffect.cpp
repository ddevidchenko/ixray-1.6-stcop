#include "StdAfx.h"
#include "MonsterViewEffect.h"
#include "ai_monster_effector.h"
#include "../../Actor.h"
#include "../../ActorEffector.h"

namespace
{
constexpr const char* EffectorLines[] = {"duality_h", "duality_v", "gray", "blur", "noise_intensity", "noise_grain", "noise_fps",
	"color_base", "color_gray", "color_add", "time", "time_attack", "time_release", "ce_time", "ce_amplitude", "ce_period_number",
	"ce_power"};
}

void MonsterViewEffect::Load(const char* Section, const char* Line)
{
	const char* Name = pSettings->r_string(Section, Line);
	Cue = Multiplayer::Coop::EffectorSection::Parse(Name);
	Read(Name);
}

std::optional<MonsterViewEffect> MonsterViewEffect::Find(const Multiplayer::Coop::EffectorSection& Section)
{
	const xr_string Name(Section.View());
	if (!pSettings->section_exist(Name.c_str()) ||
		!std::ranges::all_of(EffectorLines, [&](const char* Line) { return pSettings->line_exist(Name.c_str(), Line); }))
	{
		return std::nullopt;
	}
	MonsterViewEffect Effect;
	Effect.Cue = Section;
	Effect.Read(Name.c_str());
	return Effect;
}

void MonsterViewEffect::Read(const char* Name)
{
	Effector.ppi.duality.h = pSettings->r_float(Name, "duality_h");
	Effector.ppi.duality.v = pSettings->r_float(Name, "duality_v");
	Effector.ppi.gray = pSettings->r_float(Name, "gray");
	Effector.ppi.blur = pSettings->r_float(Name, "blur");
	Effector.ppi.noise.intensity = pSettings->r_float(Name, "noise_intensity");
	Effector.ppi.noise.grain = pSettings->r_float(Name, "noise_grain");
	Effector.ppi.noise.fps = pSettings->r_float(Name, "noise_fps");
	VERIFY(!fis_zero(Effector.ppi.noise.fps));

	sscanf(pSettings->r_string(Name, "color_base"), "%f,%f,%f", &Effector.ppi.color_base.r, &Effector.ppi.color_base.g, &Effector.ppi.color_base.b);
	sscanf(pSettings->r_string(Name, "color_gray"), "%f,%f,%f", &Effector.ppi.color_gray.r, &Effector.ppi.color_gray.g, &Effector.ppi.color_gray.b);
	sscanf(pSettings->r_string(Name, "color_add"), "%f,%f,%f", &Effector.ppi.color_add.r, &Effector.ppi.color_add.g, &Effector.ppi.color_add.b);

	Effector.time = pSettings->r_float(Name, "time");
	Effector.time_attack = pSettings->r_float(Name, "time_attack");
	Effector.time_release = pSettings->r_float(Name, "time_release");

	Effector.ce_time = pSettings->r_float(Name, "ce_time");
	Effector.ce_amplitude = pSettings->r_float(Name, "ce_amplitude");
	Effector.ce_period_number = pSettings->r_float(Name, "ce_period_number");
	Effector.ce_power = pSettings->r_float(Name, "ce_power");
}

void MonsterViewEffect::Present(CActor& Target, float Scale) const
{
	if (&Target == Actor())
	{
		Play(Target, Scale);
	}
	else if (Target.IsWorkerOwned() && Cue)
	{
		(void)Target.WorkerViewCues().Record({*Cue, Scale});
	}
}

void MonsterViewEffect::Play(CActor& Viewer, float Scale) const
{
	Viewer.Cameras().AddCamEffector(new CMonsterEffectorHit(Effector.ce_time, Effector.ce_amplitude * Scale, Effector.ce_period_number, Effector.ce_power * Scale));
	Viewer.Cameras().AddPPEffector(new CMonsterEffector(Effector.ppi, Effector.time, Effector.time_attack, Effector.time_release, Scale));
}
