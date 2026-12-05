#pragma once

#include "../xrCore/_stl_extensions_nonalloc.h"

namespace Multiplayer
{
inline bool MapOptionEnabled(xr_string_view Options, xr_string_view Key) noexcept
{
	bool Found = false;
	auto Separator = Options.find('/');
	while (Separator != xr_string_view::npos)
	{
		Options.remove_prefix(Separator + 1);
		Separator = Options.find('/');
		const auto Option = Options.substr(0, Separator);
		if (Option.substr(0, Option.find('=')) == Key)
		{
			if (Found || Option.substr(Key.size()) != "=1")
			{
				return false;
			}
			Found = true;
		}
	}
	return Found;
}

inline bool MapLifecycleProbeRequested(xr_string_view Options) noexcept
{
	return MapOptionEnabled(Options, "coop_map_lifecycle_probe");
}

inline bool MapWorkerRequested(xr_string_view Options) noexcept
{
	return MapOptionEnabled(Options, "coop_map_worker");
}
}

