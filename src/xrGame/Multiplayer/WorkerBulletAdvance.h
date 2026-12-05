#pragma once

#include "AuthoritativeMap.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace Multiplayer
{
struct WorkerBulletBudget
{
	u32 Substeps = 0;
	f32 SubstepSeconds = 0;

	[[nodiscard]] static WorkerBulletBudget ForTick(int Frequency, f32 TimeFactor) noexcept
	{
		// Check the representation so finite-only floating-point optimization
		// cannot remove validation of a non-finite configured scale.
		static_assert(std::numeric_limits<f32>::is_iec559);
		const volatile u32 Bits = std::bit_cast<u32>(TimeFactor);
		constexpr u32 PositiveInfinity = 0x7f800000u;
		if (Frequency <= 0 || !Bits || Bits >= PositiveInfinity)
		{
			return {};
		}

		// Use the console limits to bound work. Spend the whole tick's budget
		// with no leftover time that could be applied to a newly launched bullet.
		constexpr int MinFrequency = 10;
		constexpr int MaxFrequency = 1000;
		constexpr f64 MinTimeFactor = .001;
		constexpr f64 MaxTimeFactor = 10.;
		constexpr f64 TickSeconds = std::chrono::duration<f64>(FixedStepClock::Period).count();
		const f64 Seconds = TickSeconds * std::clamp(static_cast<f64>(TimeFactor), MinTimeFactor, MaxTimeFactor);
		const int SolverFrequency = std::clamp(Frequency, MinFrequency, MaxFrequency);
		const u32 Substeps = static_cast<u32>(std::ceil(Seconds * SolverFrequency));
		return {Substeps, static_cast<f32>(Seconds / Substeps)};
	}
};

class WorkerBulletAdvance
{
public:
	template <class Travel, class Dispatch, class Finish>
	[[nodiscard]] bool Run(const AuthoritativeMap& Authority, WorkerBulletBudget Budget, Travel AdvanceSubstep,
		Dispatch DispatchEvents, Finish FinishTick) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Weapons || Phase->Tick <= LastTick)
		{
			return false;
		}
		LastTick = Phase->Tick;

		for (u32 Step = 0; Step < Budget.Substeps; ++Step)
		{
			AdvanceSubstep(Budget.SubstepSeconds);
			DispatchEvents();
		}
		FinishTick();
		return true;
	}

private:
	u64 LastTick = 0;
};
}

