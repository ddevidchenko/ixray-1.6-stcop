#pragma once

#include "FixedStepClock.h"

#include <bit>
#include <limits>

namespace Multiplayer
{
class WorkerGameClock
{
public:
	WorkerGameClock(u64 GameTime, f32 TimeFactor) noexcept :
		Anchor(GameTime), Current(GameTime), Rate(ValidFactor(TimeFactor) ? TimeFactor : 0.f)
	{}

	[[nodiscard]] u64 StartTime() const noexcept { return Anchor; }
	[[nodiscard]] u64 Time() const noexcept { return Current; }
	[[nodiscard]] f32 Factor() const noexcept { return Rate; }

	void Advance(u64 Tick) noexcept
	{
		if (Tick <= LastTick)
		{
			return;
		}

		constexpr auto TickMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(FixedStepClock::Period).count();
		const f64 Elapsed = static_cast<f64>(Tick - LastTick) * TickMilliseconds * Rate + Fraction;
		LastTick = Tick;
		constexpr u64 LastGameTime = (std::numeric_limits<u64>::max)();
		if (Elapsed >= static_cast<f64>(LastGameTime))
		{
			Current = LastGameTime;
			Fraction = 0.0;
			return;
		}

		const u64 Whole = static_cast<u64>(Elapsed);
		if (Whole >= LastGameTime - Current)
		{
			Current = LastGameTime;
			Fraction = 0.0;
			return;
		}

		Current += Whole;
		Fraction = Elapsed - static_cast<f64>(Whole);
	}

	void SetFactor(f32 TimeFactor) noexcept
	{
		if (ValidFactor(TimeFactor))
		{
			Anchor = Current;
			Rate = TimeFactor;
		}
	}

	void SetTime(u64 GameTime, f32 TimeFactor) noexcept
	{
		if (ValidFactor(TimeFactor))
		{
			Anchor = GameTime;
			Current = GameTime;
			Rate = TimeFactor;
			Fraction = 0.0;
		}
	}

private:
	static bool ValidFactor(f32 TimeFactor) noexcept
	{
		// Check the representation so finite-only compiler options cannot erase validation.
		static_assert(std::numeric_limits<f32>::is_iec559);
		const volatile u32 Bits = std::bit_cast<u32>(TimeFactor);
		return Bits < 0x7f800000u || Bits == 0x80000000u;
	}

	u64 Anchor;
	u64 Current;
	f32 Rate;
	u64 LastTick = 0;
	f64 Fraction = 0.0;
};

class WorkerMapClocks
{
public:
	WorkerMapClocks(u64 GameTime, f32 GameFactor, u64 EnvironmentTime, f32 EnvironmentFactor) noexcept :
		GameClock(GameTime, GameFactor), EnvironmentClock(EnvironmentTime, EnvironmentFactor)
	{}

	[[nodiscard]] WorkerGameClock& Game() noexcept { return GameClock; }
	[[nodiscard]] WorkerGameClock& Environment() noexcept { return EnvironmentClock; }

	void Advance(u64 Tick) noexcept
	{
		GameClock.Advance(Tick);
		EnvironmentClock.Advance(Tick);
	}

private:
	WorkerGameClock GameClock;
	WorkerGameClock EnvironmentClock;
};
}
