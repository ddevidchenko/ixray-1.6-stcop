////////////////////////////////////////////////////////////////////////////
//	Module 		: seniority_hierarchy_holder.cpp
//	Created 	: 12.11.2001
//  Modified 	: 03.09.2004
//	Author		: Dmitriy Iassenev, Oles Shishkovtsov, Aleksandr Maksimchuk
//	Description : Seniority hierarchy holder
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "seniority_hierarchy_holder.h"
#include "team_hierarchy_holder.h"
#include "squad_hierarchy_holder.h"
#include "group_hierarchy_holder.h"
#include "object_broker.h"

void CSeniorityHierarchyHolder::ExpireDangerLocations(const Multiplayer::PerceptionClock& Clock)
{
	for (auto* Team : teams())
	{
		if (!Team)
		{
			continue;
		}
		for (auto* Squad : Team->squads())
		{
			if (!Squad)
			{
				continue;
			}
			for (auto* Group : Squad->groups())
			{
				if (Group)
				{
					Group->ExpireDangerLocations(Clock);
				}
			}
		}
	}
}

CSeniorityHierarchyHolder::~CSeniorityHierarchyHolder	()
{
	delete_data				(m_teams);
}

CTeamHierarchyHolder &CSeniorityHierarchyHolder::team	(u32 team_id)
{
	VERIFY3					(team_id < max_team_count,"Team id is invalid : ",*SeniorityHierarchy::to_string(team_id));
	if (!m_teams[team_id])
		m_teams[team_id]	= new CTeamHierarchyHolder(this);
	return					(*m_teams[team_id]);
}
