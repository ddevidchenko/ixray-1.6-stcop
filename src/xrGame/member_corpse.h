////////////////////////////////////////////////////////////////////////////
//	Module 		: member_corpse.h
//	Created 	: 24.05.2004
//  Modified 	: 14.01.2005
//	Author		: Dmitriy Iassenev
//	Description : Member corpse class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Multiplayer/SquadTiming.h"

class CAI_Stalker;

class CMemberCorpse {
private:
	CAI_Stalker			*m_corpse;
	CAI_Stalker			*m_reactor;
	Multiplayer::SquadReactionTiming ReportedAt;

public:
	IC					CMemberCorpse	(CAI_Stalker *corpse, CAI_Stalker *reactor, const Multiplayer::PerceptionClock& Clock);
	IC	bool			operator==		(CAI_Stalker *corpse) const;
	IC	void			reactor			(CAI_Stalker *reactor);

public:
	IC	CAI_Stalker		*corpse			() const;
	IC	CAI_Stalker		*reactor		() const;
	IC const Multiplayer::SquadReactionTiming& time() const;
};

#include "member_corpse_inline.h"