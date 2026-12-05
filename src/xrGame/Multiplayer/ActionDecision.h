#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <optional>

namespace Multiplayer::Coop
{
struct ActionDecision
{
	bool Accepted;
	u16 Reason = 0;
	std::optional<u64> ShotId;
};
}

