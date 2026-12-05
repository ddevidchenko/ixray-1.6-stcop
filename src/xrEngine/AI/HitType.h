#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace ALife
{
	enum EHitType {
		eHitTypeBurn = u32(0),
		eHitTypeShock,
		eHitTypeChemicalBurn,
		eHitTypeRadiation,
		eHitTypeTelepatic,
		eHitTypeWound,
		eHitTypeFireWound,
		eHitTypeStrike,
		eHitTypeExplosion,
		eHitTypeWound_2,		//knife's alternative fire
		eHitTypePhysicStrike,
		eHitTypeLightBurn,
		eHitTypeMax,
	};
}

