#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "StalkerAuthority.h"

namespace Multiplayer::LocalBotMatch
{
inline constexpr char ReusableStalkerSection[] = "mp_local_stalker";

inline constexpr bool IsReusableStalker(xr_string_view Section)
{
	return Section == ReusableStalkerSection;
}

inline constexpr bool SpawnsStalkerSupplies(xr_string_view Section, StalkerRole Role)
{
	return !IsReusableStalker(Section) || Role == StalkerRole::Authority;
}
} // namespace Multiplayer::LocalBotMatch

