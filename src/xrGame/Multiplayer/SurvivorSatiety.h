#pragma once

#include "../PlayerAddiction.h"
#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <optional>

namespace Multiplayer::Coop
{
enum class SatietyMode { Survival, LegacyMultiplayer };

struct SatietyEffects
{
	float Health = 0.f;
	float Power = 0.f;
};

[[nodiscard]] constexpr float SatietyHealthFactor(float Current, float Critical) noexcept
{
	const float Offset = Current - Critical;
	if (Offset == 0.f)
	{
		return 0.f;
	}
	return Offset / (Offset > 0.f ? 1.f - Critical : Critical);
}

[[nodiscard]] inline SatietyEffects AdvanceSatiety(PlayerAddiction& Satiety, SatietyMode Mode,
	float Seconds, float BoostPowerRestore, bool ApplyEffects) noexcept
{
	if (Seconds <= 0.f)
	{
		return {};
	}
	const float PowerBoost = Satiety.PowerBoost + BoostPowerRestore;
	if (Mode == SatietyMode::LegacyMultiplayer)
	{
		return {0.f, PowerBoost * Seconds};
	}

	if (Satiety.Current > 0.f)
	{
		Satiety.Current = std::clamp(Satiety.Current - Satiety.Variability * Seconds, 0.f, 1.f);
	}
	if (!ApplyEffects)
	{
		return {};
	}
	return {Satiety.HealthBoost * SatietyHealthFactor(Satiety.Current, Satiety.Critical) * Seconds,
		PowerBoost * Satiety.Current * Seconds};
}

// The scheduler samples the worker clock when this body takes its condition turn.
class WorkerSatietyClock
{
public:
	[[nodiscard]] float Advance(u64 SimulationMilliseconds) noexcept
	{
		if (!Last)
		{
			Last = SimulationMilliseconds;
			return 0.f;
		}
		if (SimulationMilliseconds <= *Last)
		{
			return 0.f;
		}
		const u64 Elapsed = SimulationMilliseconds - *Last;
		Last = SimulationMilliseconds;
		return static_cast<float>(Elapsed) / 1000.f;
	}

	void Reset() noexcept { Last.reset(); }

private:
	std::optional<u64> Last;
};
}
