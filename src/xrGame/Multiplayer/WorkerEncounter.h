#pragma once

#include "FixedStepClock.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <optional>
#include <string_view>

namespace Multiplayer
{
class WorkerEncounter
{
public:
	enum class Stage { Mutant, Stalker, Grenade, Anomaly };
	enum class Mark { Seeded, Steered, Melee, Stalker, Armed, Exploded, Grenade, Anomaly, Missing };

	static constexpr u64 StageTimeout = std::chrono::seconds{24} / FixedStepClock::Period;
	static constexpr std::size_t ObjectsPerStage = 2;
	static constexpr xr_array<std::string_view, 8> FixtureNames{
		"w3_boar", "w3_melee_target", "w3_gun_stalker_a", "w3_gun_stalker_b",
		"w3_grenade", "w3_grenade_target", "w3_thermal_zone", "w3_thermal_target"};

	[[nodiscard]] bool IsComplete() const noexcept { return Next == Stages.size(); }
	[[nodiscard]] bool HasEvidence() const noexcept { return Next != 0; }
	[[nodiscard]] bool IsFailed() const noexcept { return Failed; }
	[[nodiscard]] bool Expired(u64 Tick) const noexcept
	{
		return Open && Tick >= StageTick && Tick - StageTick >= StageTimeout;
	}

	// Only the next Boundary can open a stage after the previous stage commits.
	[[nodiscard]] std::optional<Stage> OpenStage(u64 Tick) noexcept
	{
		if (Open || IsComplete() || Failed || Tick <= LastTick)
		{
			return std::nullopt;
		}
		Open = true;
		StageTick = Tick;
		return Stages[Next];
	}

	[[nodiscard]] bool Record(u64 Tick, Mark Evidence) noexcept
	{
		const bool SharesTick = Evidence == Mark::Melee || Evidence == Mark::Grenade;
		if (!Open || Failed || IsComplete() || Tick < StageTick || Tick < LastTick || (Tick == LastTick && !SharesTick) ||
			static_cast<std::size_t>(Evidence) != Next)
		{
			return false;
		}
		constexpr u64 FuseTicks = std::chrono::seconds{1} / FixedStepClock::Period;
		if (Evidence == Mark::Exploded && Tick - LastTick != FuseTicks)
		{
			return false;
		}
		const auto Stage = Stages[Next++];
		LastTick = Tick;
		Open = !IsComplete() && Stages[Next] == Stage;
		return true;
	}

	void Fail() noexcept
	{
		Failed = true;
		Open = false;
	}

private:
	static constexpr xr_array<Stage, 8> Stages{
		Stage::Mutant, Stage::Mutant, Stage::Mutant, Stage::Stalker,
		Stage::Grenade, Stage::Grenade, Stage::Grenade, Stage::Anomaly};
	std::size_t Next = 0;
	u64 StageTick = 0;
	u64 LastTick = 0;
	bool Open = false;
	bool Failed = false;
};
}
