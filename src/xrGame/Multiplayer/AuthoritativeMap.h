#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <type_traits>

namespace Multiplayer
{
// One lifecycle per server map. Its owner serializes startup, ticks and teardown.
class AuthoritativeMap
{
public:
	template <class Prepare>
	bool Initialize(Prepare PrepareMap)
	{
		if (Map != MapState::Empty)
		{
			return false;
		}
		Map = MapState::Initializing;
		const bool Prepared = PrepareMap();
		Map = Prepared && Map == MapState::Initializing ? MapState::Ready : MapState::Stopped;
		return Map == MapState::Ready;
	}

	template <class Open>
	bool OpenAdmission(Open OpenTransport)
	{
		if (Map != MapState::Ready || Admission != AdmissionState::Closed || Ticking)
		{
			return false;
		}
		Admission = AdmissionState::Opening;
		const bool Opened = OpenTransport();
		Admission = Opened && Map == MapState::Ready ? AdmissionState::Open : AdmissionState::Closed;
		return Admission == AdmissionState::Open;
	}

	template <class Advance>
	bool Tick(Advance AdvanceMap)
	{
		return Admission == AdmissionState::Closed && RunTick([&] {
			if constexpr (std::is_void_v<decltype(AdvanceMap())>)
			{
				AdvanceMap();
				return true;
			}
			else
			{
				return AdvanceMap();
			}
		});
	}

	template <class Input, class Advance, class Output>
	bool TickWithClients(Input Receive, Advance AdvanceMap, Output Publish)
	{
		return Admission == AdmissionState::Open && RunTick([&] {
			Receive();
			if (Map != MapState::Ready)
			{
				return false;
			}
			AdvanceMap();
			if (Map == MapState::Ready)
			{
				Publish();
			}
			return true;
		});
	}

	void Stop() noexcept
	{
		Admission = AdmissionState::Closed;
		Map = MapState::Stopped;
	}

private:
	enum class MapState { Empty, Initializing, Ready, Stopped };
	enum class AdmissionState { Closed, Opening, Open };

	template <class Advance>
	bool RunTick(Advance AdvanceMap)
	{
		if (Map != MapState::Ready || Ticking)
		{
			return false;
		}
		struct TickGuard
		{
			bool& Ticking;
			~TickGuard() { Ticking = false; }
		};
		Ticking = true;
		const TickGuard Guard{Ticking};
		return AdvanceMap();
	}

	MapState Map = MapState::Empty;
	AdmissionState Admission = AdmissionState::Closed;
	bool Ticking = false;
};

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

