////////////////////////////////////////////////////////////////////////////
//	Module 		: agent_location_manager.cpp
//	Created 	: 24.05.2004
//  Modified 	: 14.01.2005
//	Author		: Dmitriy Iassenev
//	Description : Agent location manager
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "agent_location_manager.h"
#include "agent_manager.h"
#include "agent_member_manager.h"
#include "agent_enemy_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "cover_point.h"
#include "Level.h"

const float MIN_SUITABLE_ENEMY_DISTANCE = 3.f;//10.f;

namespace
{
Multiplayer::PerceptionClock SquadDangerClock() noexcept
{
	if (g_pGameLevel)
	{
		return Level().WorkerPerceptionClock();
	}
	return Multiplayer::PerceptionClock(Device.dwTimeGlobal);
}
}

struct CDangerLocationPredicate {
	Fvector				m_position;

	IC			CDangerLocationPredicate	(const Fvector &position)
	{
		m_position		= position;
	}

	IC	bool	operator()	(const CAgentLocationManager::CDangerLocationPtr &location) const
	{
		return			(*location == m_position);
	}
};

IC	CAgentLocationManager::CDangerLocationPtr CAgentLocationManager::location	(const Fvector &position)
{
	LOCATIONS::iterator	I = std::find_if(m_danger_locations.begin(),m_danger_locations.end(),CDangerLocationPredicate(position));
	if (I != m_danger_locations.end())
		return			(*I);
	return				(0);
}

bool CAgentLocationManager::suitable	(CAI_Stalker *object, const CCoverPoint *location, bool use_enemy_info) const
{
	CAgentMemberManager::const_iterator	I = this->object().member().members().begin();
	CAgentMemberManager::const_iterator	E = this->object().member().members().end();
	for ( ; I != E; ++I) {
		if ((*I)->object().ID() == object->ID())
			continue;

		if (!(*I)->cover()) {
			if (this->object().member().registered_in_combat(&(*I)->object()))
				continue;

			if ((*I)->object().Position().distance_to_sqr(location->position()) <= _sqr(5.f))
				return					(false);

			continue;
		}

		// check if member cover is too close
		if ((*I)->cover()->m_position.distance_to_sqr(location->position()) <= _sqr(5.f))
			// so member cover is too close
//			if ((*I)->object().Position().distance_to_sqr(location->position()) <= object->Position().distance_to_sqr(location->position()))
			// check if member to its cover is more close than we to our cover
			if ((*I)->object().Position().distance_to_sqr((*I)->cover()->m_position) <= object->Position().distance_to_sqr(location->position()) + 2.f)
				return				(false);
	}

	if (use_enemy_info) {
		CAgentEnemyManager::ENEMIES::const_iterator	I_ = this->object().enemy().enemies().begin();
		CAgentEnemyManager::ENEMIES::const_iterator	E_ = this->object().enemy().enemies().end();
		for ( ; I_ != E_; ++I_)
			if ((*I_).m_enemy_position.distance_to_sqr(location->position()) < _sqr(MIN_SUITABLE_ENEMY_DISTANCE))
				return				(false);
	}

	return							(true);
}

void CAgentLocationManager::make_suitable	(CAI_Stalker *object, const CCoverPoint *location) const
{
	this->object().member().member(object).cover(location);

	if (!location)
		return;

	CAgentMemberManager::const_iterator	I = this->object().member().members().begin();
	CAgentMemberManager::const_iterator	E = this->object().member().members().end();
	for ( ; I != E; ++I) {
		if ((*I)->object().ID() == object->ID())
			continue;

		if (!(*I)->cover())
			continue;

		// check if member cover is too close
		if ((*I)->cover()->m_position.distance_to_sqr(location->position()) <= _sqr(5.f)) {
//			Msg						("%6d : object [%s] disabled cover for object [%s]",Device.dwFrame,*object->cName(),*(*I)->object().cName());
			(*I)->object().on_cover_blocked	((*I)->cover());
			(*I)->cover						(0);
		}
	}
}

void CAgentLocationManager::add(CDangerLocationPtr Location)
{
	const auto Clock = SquadDangerClock();
	auto& Members = object().member();
	for (auto* Member : Members.members())
	{
		if (Location->mask().test(Members.mask(&Member->object())))
		{
			Member->object().on_danger_location_add(*Location);
		}
	}

	if (auto Existing = location(Location->position()))
	{
		Existing->Timing.Refresh(Clock, Location->Timing);
		Existing->m_radius = std::max(Existing->m_radius, Location->m_radius);
	}
	else
	{
		Location->Timing.Start(Clock);
		m_danger_locations.push_back(Location);
	}
}

void CAgentLocationManager::ExpireDangerLocations(const Multiplayer::PerceptionClock& Clock)
{
	auto& Members = object().member();
	std::erase_if(m_danger_locations, [&](const CDangerLocationPtr& Location) {
		if (Location->useful(Clock))
		{
			return false;
		}

		for (auto* Member : Members.members())
		{
			if (Location->mask().test(Members.mask(&Member->object())))
			{
				Member->object().on_danger_location_remove(*Location);
			}
		}
		return true;
	});
}

float CAgentLocationManager::danger(const CCoverPoint* Cover, CAI_Stalker* Member) const
{
	const auto Clock = SquadDangerClock();
	const u64 Mask = object().member().mask(Member);
	float Result = 1.f;
	for (const auto& Location : m_danger_locations)
	{
		if (!Location->mask().test(Mask))
		{
			continue;
		}

		const auto Factor = Location->Timing.CoverFactor(Clock);
		if (Factor && 1.f + Location->position().distance_to(Cover->position()) <= Location->m_radius)
		{
			Result *= *Factor;
		}
	}
	return Result;
}

void CAgentLocationManager::update()
{
	const auto Clock = SquadDangerClock();
	if (!Clock.SimulationTime())
	{
		ExpireDangerLocations(Clock);
	}
}

void CAgentLocationManager::remove_links(CObject *object)
{
	m_danger_locations.erase	(
		std::remove_if(	
			m_danger_locations.begin(),
			m_danger_locations.end(),
			CRemoveDangerObject(object)
		),
		m_danger_locations.end()
	);
}
