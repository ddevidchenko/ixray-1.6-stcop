#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace Multiplayer
{
// Times are monster milliseconds.
struct PoltergeistFlameParams
{
	// How long a flame prepares before it fires.
	u32 FireDelay = 0;
	// How long a flame fires.
	u32 FirePlay = 0;
	// The wait after a landed hit before the flame can hit again.
	u32 HitDelay = 0;
	// Flames burning at once.
	u32 Count = 0;
	// The wait after a flame starts before the next one can start.
	u32 Delay = 0;
};

// The flames of a poltergeist and their timing. Each flame prepares, fires at its target and burns out. Every deadline
// is strict, and a state starts at the update that enters it. The owner decides where a flame burns and whether a ray
// hits, and keeps its presentation in Payload.
template <class Payload>
class PoltergeistFlames
{
public:
	// Fewer than Count flames burn, and the last one started more than Delay ago.
	[[nodiscard]] bool CanStart(u32 Now, const PoltergeistFlameParams& Params) const
	{
		return Flames.size() < Params.Count && (!LastStart || Elapsed(*LastStart, Now, Params.Delay));
	}

	void Start(u32 Now, u16 Target, Payload Data)
	{
		Flames.push_back({std::move(Data), Target, State::Prepare, Now, std::nullopt});
		LastStart = Now;
	}

	// Advances every flame once, in start order. Fire(Payload&) starts the fire. Hit(Payload&, u16 Target) casts a ray
	// and returns whether it struck the target. Stop(Payload&) ends a burnt-out flame before it is removed.
	template <class FireFn, class HitFn, class StopFn>
	void Advance(u32 Now, const PoltergeistFlameParams& Params, FireFn&& Fire, HitFn&& Hit, StopFn&& Stop)
	{
		std::size_t Kept = 0;
		for (std::size_t Index = 0; Index < Flames.size(); ++Index)
		{
			Flame& Current = Flames[Index];
			if (!AdvanceFlame(Current, Now, Params, Fire, Hit))
			{
				Stop(Current.Data);
				continue;
			}
			if (Kept != Index)
			{
				Flames[Kept] = std::move(Current);
			}
			++Kept;
		}
		Flames.erase(Flames.begin() + static_cast<std::ptrdiff_t>(Kept), Flames.end());
	}

	// The object left the level, so a later object with its ID is safe from these flames.
	void Forget(u16 Id)
	{
		for (Flame& Current : Flames)
		{
			if (Current.Target == Id)
			{
				Current.Target.reset();
			}
		}
	}

	// Release(Payload&) ends each flame. The next flame starts without waiting for the delay.
	template <class ReleaseFn>
	void Clear(ReleaseFn&& Release)
	{
		for (Flame& Current : Flames)
		{
			Release(Current.Data);
		}
		Flames.clear();
		LastStart.reset();
	}

	[[nodiscard]] std::size_t Size() const noexcept { return Flames.size(); }

private:
	enum class State : u8
	{
		Prepare,
		Fire,
	};

	struct Flame
	{
		Payload Data;
		std::optional<u16> Target;
		State Phase;
		u32 PhaseStart;
		std::optional<u32> LastHit;
	};

	// Returns false when the flame burns out.
	template <class FireFn, class HitFn>
	static bool AdvanceFlame(Flame& Current, u32 Now, const PoltergeistFlameParams& Params, FireFn& Fire, HitFn& Hit)
	{
		if (Current.Phase == State::Prepare)
		{
			if (!Elapsed(Current.PhaseStart, Now, Params.FireDelay))
			{
				return true;
			}
			Current.Phase = State::Fire;
			Current.PhaseStart = Now;
			Fire(Current.Data);
		}

		if (Elapsed(Current.PhaseStart, Now, Params.FirePlay))
		{
			return false;
		}
		if (Current.Target && (!Current.LastHit || Elapsed(*Current.LastHit, Now, Params.HitDelay)) && Hit(Current.Data, *Current.Target))
		{
			Current.LastHit = Now;
		}
		return true;
	}

	// Strictly more than Duration has passed since Since. An earlier reading is no wait at all.
	[[nodiscard]] static bool Elapsed(u32 Since, u32 Now, u32 Duration) noexcept
	{
		return Now > Since && Now - Since > Duration;
	}

	std::vector<Flame> Flames;
	std::optional<u32> LastStart;
};
} // namespace Multiplayer
