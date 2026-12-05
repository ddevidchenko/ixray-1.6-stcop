////////////////////////////////////////////////////////////////////////////
//	Module 		: dynamic_obstacles_avoider.cpp
//	Created 	: 16.05.2007
//  Modified 	: 16.05.2007
//	Author		: Dmitriy Iassenev
//	Description : dynamic obstacles avoider
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "dynamic_obstacles_avoider.h"
#include "ai_space.h"
#include "moving_objects.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai/stalker/ai_stalker.h"
#include "moving_object.h"

#include <algorithm>

#ifndef MASTER_GOLD
#include "ai_debug.h"
#endif

bool dynamic_obstacles_avoider::WorkerEnabled()
{
#ifndef MASTER_GOLD
	return psAI_Flags.test(aiObstaclesAvoiding) && !psAI_Flags.test(aiObstaclesAvoidingStatic);
#else
	return true;
#endif
}

void dynamic_obstacles_avoider::UpdateWorker(const obstacles_query* Candidates, const Multiplayer::PerceptionClock& Clock)
{
	on_before_query();
	const auto Radius = WorkerRefresh.TryCandidateRadius(Clock, Candidates && !Candidates->obstacles().empty());
	if (!Radius)
	{
		m_inactive_query.clear();
		m_active_query.clear();
		return;
	}

	m_current_iteration.copy(*Candidates);
	// Native equality compares areas. A different NPC can occupy the same area.
	const auto Key = &obstacles_query::OBSTACLES::value_type::first;
	if (!std::ranges::equal(m_current_iteration.obstacles(), m_last_iteration.obstacles(), {}, Key, Key))
	{
		m_last_iteration.clear();
	}
	// The native intersection compares obstacle entries including their area CRC.
	(void)m_current_iteration.area();
	m_inactive_query.set_intersection(m_current_iteration);
	m_active_query.set_intersection(m_current_iteration);
	ProcessQuery(true, *Radius);
}

void dynamic_obstacles_avoider::query			()
{
	ai().moving_objects().query_action_dynamic(
		object().get_moving_object()
	);

	m_current_iteration.swap		(object().get_moving_object()->dynamic_query());
}

bool dynamic_obstacles_avoider::movement_enabled() const
{
	switch (object().get_moving_object()->action()) {
		case moving_object::action_wait : {
			return	(false);
		}
		case moving_object::action_move : {
			return	(true);
		}
		default : NODEFAULT;
	}
#ifdef DEBUG
	return			(false);
#endif //DEBUG
}

bool dynamic_obstacles_avoider::process_query	(const bool &change_path_state)
{
	if (!movement_enabled())
		return		(true);

	m_inactive_query.set_intersection	(m_current_iteration);
	m_active_query.set_intersection		(m_current_iteration);

	return			(inherited::process_query(change_path_state));
}
