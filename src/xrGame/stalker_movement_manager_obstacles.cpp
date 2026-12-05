////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_movement_manager_obstacles.cpp
//	Created 	: 27.03.2007
//  Modified 	: 27.03.2007
//	Author		: Dmitriy Iassenev
//	Description : Stalker movement manager: dynamic obstacles avoidance
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "stalker_movement_manager_obstacles.h"
#include "stalker_movement_manager_space.h"
#include "ai_space.h"
#include "ai/stalker/ai_stalker.h"
#include "restricted_object_obstacle.h"
#include "level_path_manager.h"
#include "ai_object_location.h"
#include "detail_path_manager.h"
#include "stalker_animation_manager.h"
#include "doors_actor.h"
#include "doors_manager.h"
#include "level_path_builder.h"
#include "Level.h"
#include "PHMovementControl.h"
#include "../xrPhysics/PHCharacterAvoidance.h"

#ifndef MASTER_GOLD
#	include "ai_debug.h"
#endif // MASTER_GOLD

static const u32 fail_check_time	= 1000;

stalker_movement_manager_obstacles::stalker_movement_manager_obstacles	(CAI_Stalker *object) :
	inherited						(object),
	m_last_dest_vertex_id			(u32(-1)),
	m_last_fail_time				(0),
	m_failed_to_build_path			(false)
{
	m_doors_actor					= new doors::actor(*object);
	m_static_obstacles.construct	(this, m_failed_to_build_path);
	m_dynamic_obstacles.construct	(this, m_failed_to_build_path);
}

stalker_movement_manager_obstacles::~stalker_movement_manager_obstacles	()
{
	xr_delete						(m_doors_actor);
}

void stalker_movement_manager_obstacles::Load	( const char* section )
{
	inherited::Load					( section );

	level_path_builder().use_delay_after_fail	( false );
}

void stalker_movement_manager_obstacles::reinit()
{
	inherited::reinit();
	m_static_obstacles.ResetWorkerRefresh();
}

CRestrictedObject *stalker_movement_manager_obstacles::create_restricted_object	()
{
	m_restricted_object				= 
		new CRestrictedObjectObstacle(
			&object(),
			m_static_obstacles.active_query(),
			m_dynamic_obstacles.active_query()
		);

	return							(m_restricted_object);
}

void stalker_movement_manager_obstacles::rebuild_path				()
{
	level_path().make_inactual		();
	
	// building level path
	set_build_path_at_once			();
	update_path						();
	
	// building detail path
	set_build_path_at_once			();
	update_path						();
}

bool stalker_movement_manager_obstacles::apply_border				(const obstacles_query &query)
{
	u32								start_vertex_id = object().ai_location().level_vertex_id();
	u32								dest_vertex_id = WalkDestinationVertex();
	ILevelGraph						&graph = ai().level_graph();

	restricted_object().CRestrictedObject::add_border(start_vertex_id,dest_vertex_id);

	AREA::const_iterator			B = query.area().begin(), I = B;
	AREA::const_iterator			E = query.area().end();
	for ( ; I != E; ++I) {
		if ((*I == dest_vertex_id))
			continue;

		if (*I == start_vertex_id)
			continue;
		
		graph.set_mask_no_check		(*I);
	}

	return							(true);
}

void stalker_movement_manager_obstacles::remove_border				(const obstacles_query &query)
{
	restricted_object().CRestrictedObject::remove_border();
	ILevelGraph						&graph = ai().level_graph();
	AREA::const_iterator			I = query.area().begin();
	AREA::const_iterator			E = query.area().end();
	for ( ; I != E; ++I)
		graph.clear_mask_no_check	(*I);
}

bool stalker_movement_manager_obstacles::can_build_restricted_path	(const obstacles_query &query)
{
	if (!apply_border(query)) {
		VERIFY						(!restricted_object().applied());
		return						(false);
	}


	m_failed_to_build_path			= !ai().level_graph().Search(object().ai_location().level_vertex_id(),WalkDestinationVertex(),m_temp_path,type_max(float),0xFFFFFFFF,4096);


	remove_border					(query);

	VERIFY							(!restricted_object().applied());

	return							(!m_failed_to_build_path);
}

bool stalker_movement_manager_obstacles::RouteDoorReady(float Speed)
{
	return !m_doors_actor || ai().doors().actualize_doors_state(*m_doors_actor, Speed);
}

bool stalker_movement_manager_obstacles::CanFollowRoute(CPHMovementControl& Physics, u32 ProgressTime,
	const obstacles_query* DynamicCandidates)
{
	VERIFY(m_doors_actor);
	const bool Worker = WorkerRoutePreparing();
	if (Worker && (!actual_all() || level_path().failed() || detail().failed()))
	{
		ProgressCheckTime = 0;
		return false;
	}
	if (!(Worker ? WorkerDoorOpenedForRoute() : RouteDoorReady(old_desirable_speed())))
	{
		ProgressCheckTime = 0;
		return false;
	}

#ifndef MASTER_GOLD
	if (!psAI_Flags.test(aiObstaclesAvoiding))
	{
		ProgressCheckTime = 0;
		return true;
	}
#endif

	if ((!Worker && Device.dwTimeGlobal < m_last_fail_time + fail_check_time) || !move_along_path())
	{
		ProgressCheckTime = 0;
		return true;
	}

	bool DynamicRebuild = false;
	const bool WorkerDynamic = Worker && dynamic_obstacles_avoider::WorkerEnabled();
	if (Worker)
	{
		if (WorkerDynamic)
		{
			if (!DynamicCandidates)
			{
				m_dynamic_obstacles.UpdateWorker(obstacles_query{});
				ProgressCheckTime = 0;
				return false;
			}
			m_dynamic_obstacles.UpdateWorker(*DynamicCandidates);
			DynamicRebuild = m_dynamic_obstacles.need_path_to_rebuild();
		}
		else
		{
			m_dynamic_obstacles.UpdateWorker(obstacles_query{});
		}
		m_static_obstacles.UpdateWorkerStatic(Level().WorkerPerceptionClock());
	}
	else
	{
#ifndef MASTER_GOLD
		if (psAI_Flags.test(aiObstaclesAvoidingStatic))
#endif
		{
			m_dynamic_obstacles.update();
			if (!m_dynamic_obstacles.movement_enabled())
			{
				ProgressCheckTime = 0;
				return false;
			}
		}
#ifndef MASTER_GOLD
		DynamicRebuild = !psAI_Flags.test(aiObstaclesAvoidingStatic) && m_dynamic_obstacles.need_path_to_rebuild();
#endif
		m_static_obstacles.update();
	}
	bool Rebuilt = DynamicRebuild || m_static_obstacles.need_path_to_rebuild();
	if (Rebuilt)
	{
		rebuild_path();
	}

	if (!wait_for_distributed_computation() && move_along_path())
	{
		Rebuilt |= RecoverBlockedPath(Physics, ProgressTime);
	}

	// A rebuilt worker route is eligible for the next tick's conflict pass.
	return !WorkerDynamic || !Rebuilt;
}

void stalker_movement_manager_obstacles::move_along_path(CPHMovementControl* MovementControl, Fvector& Position, float Delta)
{
	VERIFY(MovementControl);
	if (CanFollowRoute(*MovementControl, Device.dwTimeGlobal))
	{
		inherited::move_along_path(MovementControl, Position, Delta);
		return;
	}

	const float RequestedSpeed = old_desirable_speed();
	set_desirable_speed(0.f);
	const xr_scope_exit RestoreSpeed([&] { set_desirable_speed(RequestedSpeed); });
	inherited::move_along_path(MovementControl, Position, Delta);
}

stalker_movement_manager_obstacles::DetourResult stalker_movement_manager_obstacles::TryBuildDetour(const CAI_Stalker& Blocker)
{
	auto& DynamicQuery = m_dynamic_obstacles.active_query();
	obstacles_query DetourQuery;
	DetourQuery.copy(DynamicQuery);
	DetourQuery.add(&Blocker);
	DetourQuery.merge(m_static_obstacles.active_query());

	const bool FailedBefore = m_failed_to_build_path;
	const bool HasDetour = can_build_restricted_path(DetourQuery);
	m_failed_to_build_path = FailedBefore;
	if (!HasDetour)
	{
		return DetourResult::Unchanged;
	}

	// Keep this moving NPC in the obstacle mask only for the synchronous rebuild.
	{
		DetourQuery.swap(DynamicQuery);
		const bool PreviouslySpeculative = WorkerRouteSpeculative;
		WorkerRouteSpeculative = true;
		const xr_scope_exit RestoreQuery([&] {
			WorkerRouteSpeculative = PreviouslySpeculative;
			DetourQuery.swap(DynamicQuery);
		});
		rebuild_path();
	}
	if (!level_path().failed() && !detail().failed() && detail().actual())
	{
		return DetourResult::Detour;
	}

	rebuild_path();
	return DetourResult::Rebuilt;
}

bool stalker_movement_manager_obstacles::RecoverBlockedPath(CPHMovementControl& MovementControl, u32 Now)
{
	constexpr u32 StallDuration = 750;
	constexpr u32 PassageCooldown = 1750;
	constexpr float MinProgress = 0.2f;
	const Fvector& Position = object().Position();
	if (!ProgressCheckTime || Position.distance_to_xz_sqr(ProgressPosition) >= _sqr(MinProgress))
	{
		ProgressPosition = Position;
		ProgressCheckTime = Now;
		LastDetourBlockerId = u16(-1);
		return false;
	}

	if (Now - ProgressCheckTime < StallDuration)
	{
		return false;
	}
	ProgressCheckTime = Now;

	const u16 BlockerId = RecentAICharacterContact(MovementControl.character());
	auto* Candidate = BlockerId != u16(-1) ? Level().Objects.net_Find(BlockerId) : nullptr;
	auto* Blocker = Candidate ? Candidate->cast_stalker() : nullptr;
	if (!Blocker || Blocker == &object() || Blocker->getDestroy() || !Blocker->g_Alive())
	{
		return false;
	}

	// Contacts behind the stalker do not obstruct its current route.
	const Fvector Direction = Fvector().sub(path_position(0.5f), Position);
	const Fvector Offset = Fvector().sub(Blocker->Position(), Position);
	if (Direction.x * Offset.x + Direction.z * Offset.z <= 0.f)
	{
		return false;
	}

	auto Detour = DetourResult::Unchanged;
	if (LastDetourBlockerId != BlockerId)
	{
		LastDetourBlockerId = BlockerId;
		Detour = TryBuildDetour(*Blocker);
		if (Detour == DetourResult::Detour)
		{
			return true;
		}
	}

	if (!LastPassageTime || Now - LastPassageTime >= PassageCooldown)
	{
		AllowAICharacterPassage(MovementControl.character(), BlockerId);
		LastPassageTime = Now;
	}
	return Detour == DetourResult::Rebuilt;
}

const float &stalker_movement_manager_obstacles::prediction_speed	() const
{
	return		(object().animation().target_speed());
}

void stalker_movement_manager_obstacles::remove_links				(CObject *object)
{
	inherited::remove_links			(object);
	m_static_obstacles.remove_links	(object);
	m_dynamic_obstacles.remove_links(object);
}

static float get_distance											(
		Fvector const& a_first,
		Fvector const& a_second,
		Fvector const& b_first,
		Fvector const& b_second,
		float const safe_distance
	)
{
	Fvector2					intersection;
	switch (
			ai().level_graph().intersect(
					a_first.x,  a_first.z,
					a_second.x, a_second.z,
					b_first.x,  b_first.z,
					b_second.x, b_second.z,
					&intersection.x, &intersection.y
			)
		)
	{
		case LevelGraph::eLineIntersectionEqual :
			return						0.f;

		case LevelGraph::eLineIntersectionCollinear : {
			Fvector2 const as_af		= Fvector2().sub( Fvector2().set(a_second.x, a_second.z), Fvector2().set(a_first.x, a_first.z) );
			Fvector2 const bf_af		= Fvector2().sub( Fvector2().set(b_first.x, b_first.z), Fvector2().set(a_first.x, a_first.z) );
			float const as_af_magnitude	= as_af.magnitude();
			float const bf_af_magnitude	= bf_af.magnitude();
			Fvector2 const as_af_dir	= Fvector2( as_af ).div( as_af_magnitude );
			float const signed_distance	= as_af_dir.dotproduct(bf_af);
			float const distance		= _sqrt( _sqr(bf_af_magnitude) + _sqr(signed_distance) );
			if ( distance >= safe_distance )
				return					-1.f;

			return						0.f;
		}

		case LevelGraph::eLineIntersectionIntersect :
		{
			float a = (intersection.x - a_first.x)/(a_second.x - a_first.x);
			float y1 = b_first.y + (b_second.y - b_first.y)*a;
			float y2 = a_first.y + (a_second.y - a_first.y)*a;
			float y = std::abs(y1 - y2);
			if (y > 1.0f)
			{
				return -1.f;
			}
			return						intersection.distance_to( Fvector2().set(a_first.x, a_first.z) );
		}

		default :						NODEFAULT;
	}

#ifdef DEBUG
	return								-1.f;
#endif // #ifdef DEBUG
}

float stalker_movement_manager_obstacles::is_going_through			( Fmatrix const& matrix, Fvector const& vector, float const max_distance ) const
{
	if (!actual())
		return							-1.f;

	if (path().empty())
		return							-1.f;

	if (detail().curr_travel_point_index() >= detail().path().size() - 1)
		return							-1.f;

	Fvector start_position				= matrix.c;
	Fvector stop_position;
	matrix.transform_tiny				( stop_position, vector );

	float current_distance				= 0.f;
	float min_distance					= flt_max;
	typedef xr_vector<STravelPathPoint>	detail_path_type;
	detail_path_type::const_iterator	i = detail().path().begin() + detail().curr_travel_point_index() + 1;
	// The arena door decision applies to the same edge that recovery can exclude.
	const auto e = UsesArenaMovement() ? i + 1 : detail().path().end();
	for ( ; i != e; ++i) {
		float const distance			= get_distance((*(i - 1)).position,(*i).position,start_position,stop_position, .35f);
		min_distance					= distance > -1.f ? std::min( min_distance, distance ) : min_distance;

		current_distance				+= (*(i - 1)).position.distance_to((*i).position);
		if ( current_distance > max_distance )
			return						min_distance == flt_max ? -1.f : min_distance;
	}

	return								min_distance == flt_max ? -1.f : min_distance;
}

void stalker_movement_manager_obstacles::on_death	( )
{
	VERIFY								( m_doors_actor );
	xr_delete							( m_doors_actor );
}
