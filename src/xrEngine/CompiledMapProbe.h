#pragma once

#include "CompiledMapProbeOptions.h"

class IGame_Persistent;

namespace CompiledMapProbe
{
[[nodiscard]] IGame_Persistent* CreateSession(xr_string_view Map);
}

