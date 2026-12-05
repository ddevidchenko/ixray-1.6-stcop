#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"

#include "AuthoritativeTickPhases.h"
#include "FixedStepClock.h"

#include <optional>
#include <type_traits>

namespace Multiplayer
{
// One lifecycle per server map. Its owner serializes startup, ticks and teardown.
class AuthoritativeMap
{
public:
	enum class TickMode { Manual, FixedStep };

	AuthoritativeMap() = default;
	explicit AuthoritativeMap(TickMode TickPolicy) noexcept : Mode(TickPolicy) {}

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
		if (Mode != TickMode::Manual || Map != MapState::Ready || Admission != AdmissionState::Closed || Ticking)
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
		return Mode == TickMode::Manual && Admission == AdmissionState::Closed && RunTick([&] {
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

	// The callback confirms one tick. The clock records it while the map is ready.
	// A declined tick stays due for the next update.
	template <class Advance>
	[[nodiscard]] std::optional<FixedStepClock::Update> TickFixed(FixedStepClock::Duration Elapsed, Advance AdvanceMap)
	{
		return AdvanceFixed(Elapsed, AdvanceMap, [](u64) {});
	}

	// Both callbacks are non-throwing. ExecutePhase can defer at the boundary.
	// A later failure stops the map because earlier phases may have changed it.
	// PublishTick runs after the clock records the completed tick.
	template <class Execute, class Publish>
	[[nodiscard]] std::optional<FixedStepClock::Update> TickFixedPhases(
		FixedStepClock::Duration Elapsed, Execute ExecutePhase, Publish PublishTick) noexcept
	{
		const auto ExecuteTick = [&](u64 Tick) {
			const bool Advanced = Detail::RunAuthoritativeTickPhases(Tick, [&](TickPhaseContext Context) {
				if (Context.Phase != TickPhase::Boundary)
				{
					CurrentPhase = Context;
				}
				const bool Completed = ExecutePhase(Context);
				if (!Completed && Context.Phase != TickPhase::Boundary)
				{
					Stop();
				}
				return Completed && Map == MapState::Ready;
			});
			CurrentPhase.reset();
			return Advanced;
		};
		return AdvanceFixed(Elapsed, ExecuteTick, PublishTick);
	}

	[[nodiscard]] bool IsFixedStepReady() const noexcept { return Mode == TickMode::FixedStep && Map == MapState::Ready; }
	[[nodiscard]] u64 CompletedFixedTick() const noexcept { return Clock.CompletedTick; }
	// A refused boundary has no active tick. Publication runs after the phase is cleared.
	[[nodiscard]] std::optional<TickPhaseContext> ActiveTickPhase() const noexcept
	{
		return IsFixedStepReady() ? CurrentPhase : std::nullopt;
	}

	[[nodiscard]] std::optional<u64> ActivePhasedTick() const noexcept
	{
		const auto Phase = ActiveTickPhase();
		return Phase ? std::optional(Phase->Tick) : std::nullopt;
	}

	// Reset between updates, retaining the completed tick as the map's time anchor.
	[[nodiscard]] bool ResetFixedStepClock() noexcept
	{
		if (!IsFixedStepReady() || Ticking)
		{
			return false;
		}
		Clock.ClearDebt();
		return true;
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
		Clock.ClearDebt();
	}

private:
	enum class MapState { Empty, Initializing, Ready, Stopped };
	enum class AdmissionState { Closed, Opening, Open };

	template <class Advance, class Publish>
	std::optional<FixedStepClock::Update> AdvanceFixed(FixedStepClock::Duration Elapsed, Advance& AdvanceMap, Publish&& PublishTick)
	{
		if (Mode != TickMode::FixedStep || Elapsed < FixedStepClock::Duration::zero())
		{
			return {};
		}
		std::optional<FixedStepClock::Update> Result;
		RunTick([&] {
			Result = Clock.Advance(Elapsed, [&](u64 Tick) { return AdvanceMap(Tick) && Map == MapState::Ready; }, PublishTick);
			return true;
		});
		return Result;
	}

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

	FixedStepClock Clock;
	std::optional<TickPhaseContext> CurrentPhase;
	TickMode Mode = TickMode::Manual;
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

