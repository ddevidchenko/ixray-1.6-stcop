////////////////////////////////////////////////////////////////////////////
//	Module 		: danger_explosive.h
//	Created 	: 24.05.2004
//  Modified 	: 14.01.2005
//	Author		: Dmitriy Iassenev
//	Description : Danger explosive class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "GameObject.h"
#include "Explosive.h"
#include "Multiplayer/SquadTiming.h"

class CExplosive;
class CGameObject;
class CAI_Stalker;

class CDangerExplosive {
public:
	const CExplosive	*m_grenade;
	const CGameObject	*m_game_object;
	CAI_Stalker			*m_reactor;
	Multiplayer::GrenadeReactionTiming Timing;

public:
	IC					CDangerExplosive	(const CExplosive *grenade, const CGameObject *game_object, CAI_Stalker *reactor, const Multiplayer::GrenadeReactionTiming& Timing);
	IC	bool			operator==			(const CExplosive *grenade) const;
		bool			operator==			(const u16 &id) const;
};

#include "danger_explosive_inline.h"