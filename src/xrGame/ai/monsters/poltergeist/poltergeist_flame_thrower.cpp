#include "StdAfx.h"

#include "ParticlesObject.h"
#include "poltergeist.h"
#include "../../../../xrServerEntities/xrMessages.h"
#include "../../../ai_object_location.h"
#include "../../../level_graph.h"
#include "../../../Level.h"
#include "../../../ai_space.h"
#include "../../../restricted_object.h"
#include "../../../Actor.h"
#include "../../../ActorEffector.h"
#include "../ai_monster_effector.h"

CFlamePoltergeist::CFlamePoltergeist(CPoltergeist *polter) : inherited (polter)
{
}

CFlamePoltergeist::~CFlamePoltergeist()
{
}

void CFlamePoltergeist::load(const char* section) 
{
	inherited::load(section);

	m_sound.create		(pSettings->r_string(section,"flame_sound"), st_Effect,SOUND_TYPE_WORLD);
		
	m_particles_prepare	= pSettings->r_string(section,"flame_particles_prepare");
	m_particles_fire	= pSettings->r_string(section,"flame_particles_fire");
	m_particles_stop	= pSettings->r_string(section,"flame_particles_stop");

	FlameParams.FireDelay	= pSettings->r_u32(section,"flame_fire_time_delay");
	FlameParams.FirePlay	= pSettings->r_u32(section,"flame_fire_time_play");

	m_length			= pSettings->r_float(section,"flame_length");
	m_hit_value			= pSettings->r_float(section,"flame_hit_value");
	FlameParams.HitDelay	= pSettings->r_u32(section,"flame_hit_delay");

	FlameParams.Count	= pSettings->r_u32(section,"flames_count");
	FlameParams.Delay	= pSettings->r_u32(section,"flames_delay");

	m_min_flame_dist	= pSettings->r_float(section,"flame_min_dist");
	m_max_flame_dist	= pSettings->r_float(section,"flame_max_dist");
	m_min_flame_height	= pSettings->r_float(section,"flame_min_height");
	m_max_flame_height	= pSettings->r_float(section,"flame_max_height");

	m_pmt_aura_radius	= pSettings->r_float(section,"flame_aura_radius");

	//-----------------------------------------------------------------------------------------
	// Scanner
	m_scan_radius		= pSettings->r_float(section,"flame_scan_radius");
	read_delay			(section,"flame_scan_delay_min_max",m_scan_delay_min,	m_scan_delay_max);

	
	// load scan effector
	const char* ppi_section = pSettings->r_string(section, "flame_scan_effector_section");
	m_scan_effector_info.duality.h			= pSettings->r_float(ppi_section,"duality_h");
	m_scan_effector_info.duality.v			= pSettings->r_float(ppi_section,"duality_v");
	m_scan_effector_info.gray				= pSettings->r_float(ppi_section,"gray");
	m_scan_effector_info.blur				= pSettings->r_float(ppi_section,"blur");
	m_scan_effector_info.noise.intensity	= pSettings->r_float(ppi_section,"noise_intensity");
	m_scan_effector_info.noise.grain		= pSettings->r_float(ppi_section,"noise_grain");
	m_scan_effector_info.noise.fps			= pSettings->r_float(ppi_section,"noise_fps");
	VERIFY(!fis_zero(m_scan_effector_info.noise.fps));

	sscanf(pSettings->r_string(ppi_section,"color_base"),	"%f,%f,%f", &m_scan_effector_info.color_base.r,	&m_scan_effector_info.color_base.g,	&m_scan_effector_info.color_base.b);
	sscanf(pSettings->r_string(ppi_section,"color_gray"),	"%f,%f,%f", &m_scan_effector_info.color_gray.r,	&m_scan_effector_info.color_gray.g,	&m_scan_effector_info.color_gray.b);
	sscanf(pSettings->r_string(ppi_section,"color_add"),	"%f,%f,%f", &m_scan_effector_info.color_add.r,	&m_scan_effector_info.color_add.g,	&m_scan_effector_info.color_add.b);

	m_scan_effector_time			= pSettings->r_float(ppi_section,"time");
	m_scan_effector_time_attack		= pSettings->r_float(ppi_section,"time_attack");
	m_scan_effector_time_release	= pSettings->r_float(ppi_section,"time_release");

	m_scan_sound.create		(pSettings->r_string(section,"flame_scan_sound"), st_Effect,SOUND_TYPE_WORLD);
}

const CEntityAlive* CFlamePoltergeist::FlameTarget() const
{
	return poltergeist->UsesWorkerSteering() ? poltergeist->EnemyMan.get_enemy() : Actor();
}

void CFlamePoltergeist::TryStartFlame()
{
	const CEntityAlive* Target = FlameTarget();
	if (!poltergeist->g_Alive() || !Target || poltergeist->get_actor_ignore() || !Flames.CanStart(time(), FlameParams) ||
		poltergeist->DetectionLevel(*Target) < poltergeist->get_detection_success_level())
	{
		return;
	}

	// The flame burns near a target within the aura that the poltergeist can reach.
	if (!(Target->Position().distance_to(poltergeist->Position()) < m_pmt_aura_radius) ||
		!poltergeist->control().path_builder().accessible(Target->Position()))
	{
		return;
	}

	FlameEffect Flame;
	if (!get_valid_flame_position(Target, Flame.Position))
	{
		return;
	}

	const Fvector Head = get_head_position(const_cast<CEntityAlive*>(Target));
	Flame.Direction.sub(Head, Flame.Position).normalize();
	Flame.Sound.clone(m_sound, st_Effect, SOUND_TYPE_WORLD);
	Flame.Sound.play_at_pos(poltergeist, Flame.Position);
	poltergeist->PlayParticles(m_particles_prepare, Flame.Position, Flame.Direction, true);
	Flames.Start(time(), Target->ID(), std::move(Flame));
}

void CFlamePoltergeist::AdvanceFlames()
{
	Flames.Advance(
		time(), FlameParams,
		[this](FlameEffect& Flame)
		{ Flame.Fire = poltergeist->PlayParticles(m_particles_fire, Flame.Position, Flame.Direction, false); },
		[this](FlameEffect& Flame, u16 Target) { return HitTarget(Flame, Target); },
		[this](FlameEffect& Flame) { EndFlame(Flame); });
}

bool CFlamePoltergeist::HitTarget(const FlameEffect& Flame, u16 Target)
{
	collide::rq_result Result;
	if (!Level().ObjectSpace.RayPick(Flame.Position, Flame.Direction, m_length, collide::rqtBoth, Result, nullptr) ||
		!Result.O || Result.O->ID() != Target || !(Result.range < m_length))
	{
		return false;
	}

	// The burn weakens with the distance along the flame.
	SHit Hit;
	Hit.GenHeader(GE_HIT, Target);
	Hit.whoID = poltergeist->ID();
	Hit.weaponID = poltergeist->ID();
	Hit.dir = Flame.Direction;
	Hit.power = m_hit_value - m_hit_value * Result.range / m_length;
	Hit.boneID = BI_NONE;
	Hit.p_in_bone_space.set(0.f, 0.f, 0.f);
	Hit.impulse = 0.f;
	Hit.hit_type = ALife::eHitTypeBurn;

	NET_Packet Packet;
	Hit.Write_Packet(Packet);
	poltergeist->u_EventSend(Packet);
	return true;
}

void CFlamePoltergeist::EndFlame(FlameEffect& Flame)
{
	if (Flame.Fire)
	{
		Particles::Details::Destroy(Flame.Fire);
	}
	poltergeist->PlayParticles(m_particles_stop, Flame.Position, Flame.Direction, true);
}

void CFlamePoltergeist::update_schedule()
{
	inherited::update_schedule();
	if (!poltergeist->CanUseAbility(Multiplayer::MonsterAbility::Flame))
	{
		return;
	}

	if (!poltergeist->UsesWorkerSteering())
	{
		AdvanceFlames();
	}
	TryStartFlame();
}

void CFlamePoltergeist::RunWorkerAttacks()
{
	AdvanceFlames();
}

void CFlamePoltergeist::OnObjectReleased(u16 Id)
{
	Flames.Forget(Id);
}

void CFlamePoltergeist::on_destroy()
{
	inherited::on_destroy();

	Flames.Clear([](FlameEffect& Flame)
		{
			if (Flame.Sound.is_playing())
			{
				Flame.Sound.stop();
			}
			if (Flame.Fire)
			{
				Particles::Details::Destroy(Flame.Fire);
			}
		});

	if (m_scan_sound.is_playing()) m_scan_sound.stop();
}

void CFlamePoltergeist::on_die()
{
	inherited::on_die();
	// A dead poltergeist no longer advances its flames, so they burn out at once.
	Flames.Clear([this](FlameEffect& Flame) { EndFlame(Flame); });
	if (m_scan_sound.is_playing()) m_scan_sound.stop();
}

#define FIND_POINT_ATTEMPT_COUNT	5

bool CFlamePoltergeist::get_valid_flame_position(const CObject *target_object, Fvector &res_pos)
{
	CObject* cast_target = const_cast<CObject*>(target_object);
	const CGameObject *Obj = cast_target != nullptr ? cast_target->cast_game_object() : nullptr;
	// A target off the AI mesh, such as a survivor on a map worker, has no place for a flame.
	if (!Obj || !ai().level_graph().valid_vertex_id(Obj->ai_location().level_vertex_id())) return (false);

	Fvector dir;
	float h,p;

	Fvector vertex_position;
	Fvector new_pos;

	for (u32 i=0; i<FIND_POINT_ATTEMPT_COUNT; i++) {
		
		target_object->Direction().getHP(h,p);
		h = Random.randF(0, PI_MUL_2);
		dir.setHP(h,p);
		dir.normalize();

		vertex_position = ai().level_graph().vertex_position(Obj->ai_location().level_vertex_id());
		new_pos.mad(vertex_position, dir, Random.randF(m_min_flame_dist, m_max_flame_dist));

		u32 node = ai().level_graph().check_position_in_direction(Obj->ai_location().level_vertex_id(), vertex_position, new_pos);
		if (node != u32(-1)) {
			res_pos = ai().level_graph().vertex_position(node);
			res_pos.y += Random.randF(m_min_flame_height, m_max_flame_height);
			return (true);
		}
	}


	float angle = ai().level_graph().vertex_high_cover_angle(Obj->ai_location().level_vertex_id(),PI_DIV_6,std::less<float>());

	dir.set(1.f,0.f,0.f);
	dir.setHP(angle + PI, 0.f);
	dir.normalize();

	vertex_position = ai().level_graph().vertex_position(Obj->ai_location().level_vertex_id());
	new_pos.mad(vertex_position, dir, Random.randF(m_min_flame_dist, m_max_flame_dist));

	u32 node = ai().level_graph().check_position_in_direction(Obj->ai_location().level_vertex_id(), vertex_position, new_pos);
	if (node != u32(-1)) {
		res_pos = ai().level_graph().vertex_position(node);
		res_pos.y += Random.randF(m_min_flame_height, m_max_flame_height);
		return (true);
	}

	return (false);
}

