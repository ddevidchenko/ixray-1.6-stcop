#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer
{
struct WorkerObjectLifetime
{
	u16 Id;
	u64 Birth;

	[[nodiscard]] constexpr bool IsAssigned() const noexcept { return Id != u16(-1) && Birth != 0; }
	bool operator==(const WorkerObjectLifetime&) const = default;
};
}
