#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer
{
inline bool UsesLoopbackListener(xr_string_view Options)
{
	auto Slash = Options.find('/');
	while (Slash != xr_string_view::npos)
	{
		Options.remove_prefix(Slash + 1);
		Slash = Options.find('/');
		const auto Item = Options.substr(0, Slash);
		if (Item == "bind=loopback")
		{
			return true;
		}
	}
	return false;
}

inline constexpr u32 LoopbackIPv4 = 0x7f000001u;

inline u16 FindLoopbackPort(u32 Seed, const auto& TryListen)
{
	// GameNetworkingSockets requires a nonzero direct-IP listen port.
	constexpr u32 First = 49152;
	constexpr u32 Count = 65536 - First;
	for (u32 Attempt = 0; Attempt < 16; ++Attempt)
	{
		const auto Candidate = u16(First + ((Seed + Attempt) % Count));
		if (TryListen(Candidate))
		{
			return Candidate;
		}
	}
	return 0;
}
} // namespace Multiplayer

