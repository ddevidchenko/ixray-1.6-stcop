#pragma once

#include "AuthoritativeMap.h"

#include <algorithm>
#include <optional>

namespace Multiplayer::Coop
{
// Authored contact rules for a thrown grenade. Times are measured from arming.
struct GrenadeContactRules
{
	u32 SafeTime = 0;
	u32 DelayTime = 0;
	bool ExplodeOnKick = false;
	f32 MinExplosionSpeed = 0.f;
	bool DeactivateOnLowSpeed = false;
};

enum class GrenadeContactOutcome { Ignore, Disarm, Detonate };

// Ordinary levels and map workers share these rules.
[[nodiscard]] constexpr GrenadeContactOutcome ResolveGrenadeContact(const GrenadeContactRules& Rules, u64 SinceArming,
	f32 Speed) noexcept
{
	using enum GrenadeContactOutcome;
	if (Rules.SafeTime != 0 && Rules.SafeTime > SinceArming)
	{
		return Disarm;
	}
	if ((Rules.DelayTime != 0 && Rules.DelayTime > SinceArming) || !Rules.ExplodeOnKick)
	{
		return Ignore;
	}
	if (Rules.MinExplosionSpeed > 0.f && Speed < Rules.MinExplosionSpeed)
	{
		return Rules.DeactivateOnLowSpeed ? Disarm : Ignore;
	}
	return Detonate;
}

// The fuse of one grenade on a map worker, measured in simulation ticks. It
// counts from the active tick, or between ticks from the last completed tick.
// Solver contacts and detonation requests resolve in the next grenade pass.
class WorkerGrenadeFuse
{
	static constexpr u64 TickMilliseconds =
		std::chrono::duration_cast<std::chrono::milliseconds>(FixedStepClock::Period).count();

public:
	// Re-arming restarts the fuse. A pending detonation is kept.
	bool Arm(const AuthoritativeMap& Map, u32 Duration) noexcept
	{
		if (Detonated || !Map.IsFixedStepReady())
		{
			return false;
		}
		Armed = Arming{CurrentTick(Map), Duration};
		return true;
	}

	// A pending detonation is kept, as is an explosion event already sent on ordinary levels.
	void Disarm() noexcept { Armed.reset(); }

	[[nodiscard]] bool IsArmed() const noexcept { return Armed.has_value(); }
	[[nodiscard]] bool HasDetonated() const noexcept { return Detonated; }

	[[nodiscard]] std::optional<u64> SinceArming(const AuthoritativeMap& Map) const noexcept
	{
		if (!Armed)
		{
			return std::nullopt;
		}
		const u64 Tick = CurrentTick(Map);
		return (Tick - std::min(Tick, Armed->Tick)) * TickMilliseconds;
	}

	[[nodiscard]] std::optional<u32> Remaining(const AuthoritativeMap& Map) const noexcept
	{
		const auto Elapsed = SinceArming(Map);
		if (!Elapsed)
		{
			return std::nullopt;
		}
		return Armed->Duration - static_cast<u32>(std::min<u64>(Armed->Duration, *Elapsed));
	}

	// Physics substeps share their tick age. A detonating contact disarms the
	// fuse and detonates in this tick's grenade pass.
	GrenadeContactOutcome RecordContact(const AuthoritativeMap& Map, const GrenadeContactRules& Rules, f32 Speed) noexcept
	{
		using enum GrenadeContactOutcome;
		const auto Phase = Map.ActiveTickPhase();
		const auto Elapsed = SinceArming(Map);
		if (!Phase || Phase->Phase != TickPhase::Physics || !Elapsed)
		{
			return Ignore;
		}
		const auto Outcome = ResolveGrenadeContact(Rules, *Elapsed, Speed);
		if (Outcome == Detonate)
		{
			RequestDetonation();
		}
		if (Outcome != Ignore)
		{
			Armed.reset();
		}
		return Outcome;
	}

	// A hit can detonate an unarmed grenade.
	void RequestDetonation() noexcept { DetonationRequested = !Detonated; }

	// Runs in ResolveAndCommit and reports a detonation once.
	[[nodiscard]] bool Resolve(const AuthoritativeMap& Map) noexcept
	{
		const auto Phase = Map.ActiveTickPhase();
		if (Detonated || !Phase || Phase->Phase != TickPhase::ResolveAndCommit)
		{
			return false;
		}
		const auto Left = Remaining(Map);
		if (!DetonationRequested && Left != 0u)
		{
			return false;
		}
		Detonated = true;
		DetonationRequested = false;
		Armed.reset();
		return true;
	}

private:
	struct Arming
	{
		u64 Tick;
		u32 Duration;
	};

	[[nodiscard]] static u64 CurrentTick(const AuthoritativeMap& Map) noexcept
	{
		return Map.ActivePhasedTick().value_or(Map.CompletedFixedTick());
	}

	std::optional<Arming> Armed;
	bool DetonationRequested = false;
	bool Detonated = false;
};
}
