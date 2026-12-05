#pragma once

#include "WorkerFirearmExecution.h"

namespace Multiplayer::Coop
{
struct WorkerMagazineTiming
{
	s8 QueueSize;
	FixedStepClock::Duration ShotInterval;
	FixedStepClock::Duration SingleShotInterval{};
	FixedStepClock::Duration OpeningShotInterval{};
	FixedStepClock::Duration TriggerRecharge{};
	u32 OpeningRounds = 0;
};

enum class WorkerCartridgeSource { Magazine, Chamber };

enum class WorkerMagazineFireError : u16 { InvalidStep = 1, Unavailable, Unsupported, Empty, Cooldown, Blocked, Misfire };

[[nodiscard]] constexpr ActionDecision RejectMagazineFire(WorkerMagazineFireError Reason) noexcept
{
	return {false, static_cast<u16>(Reason)};
}

// Native configuration stores seconds as floats. Round to microseconds before
// comparing against the integer simulation clock.
[[nodiscard]] inline std::optional<FixedStepClock::Duration> WorkerMagazineDuration(f32 Seconds) noexcept
{
	using Duration = FixedStepClock::Duration;
	constexpr auto Limit = std::chrono::duration_cast<std::chrono::seconds>(Duration::max()).count() - 1;
	if (!Detail::IsFiniteFirearmValue(Seconds) || Seconds < 0.f || static_cast<f64>(Seconds) > static_cast<f64>(Limit))
	{
		return {};
	}
	return std::chrono::round<std::chrono::microseconds>(std::chrono::duration<f64>(Seconds));
}

// One cartridge decision per fixed tick. The emitter still checks native
// readiness and owns ammo, wear, and the actual projectile.
class WorkerMagazineFirearm
{
	using Duration = FixedStepClock::Duration;

public:
	explicit WorkerMagazineFirearm(WorkerFirearmBinding Binding, Duration Remaining = {}) noexcept
		: Binding(Binding), Cooldown(std::max(Remaining, Duration{})) {}

	[[nodiscard]] const WorkerFirearmBinding& GetBinding() const noexcept { return Binding; }
	[[nodiscard]] Duration RemainingCooldown() const noexcept { return std::max(Cooldown, Recharge); }

	template <class Emit>
	[[nodiscard]] ActionDecision Advance(const WorkerFirearmStep& Step, const WorkerMagazineTiming& Timing, bool UsesChamber,
		Emit EmitCartridge) noexcept
	{
		const auto& Intent = Step.Intent;
		if (!Binding.IsBound() || Intent.Binding != Binding || Step.Pose.Binding != Binding ||
			Step.Pose.Tick != Intent.Tick || Intent.Tick <= LastTick || Step.TickDuration != FixedStepClock::Period ||
			Timing.QueueSize == 0 || Timing.ShotInterval <= Duration{})
		{
			return RejectMagazineFire(WorkerMagazineFireError::InvalidStep);
		}

		const u64 Ticks = LastTick ? Intent.Tick - LastTick : 1;
		LastTick = Intent.Tick;
		const auto Elapsed = Ticks > static_cast<u64>(Duration::max() / Step.TickDuration)
			? Duration::max() : Step.TickDuration * static_cast<s64>(Ticks);
		// Carry the fractional interval only when the shot falls due on this
		// tick. An idle tick or a skipped pass earns no extra firing credit.
		const auto Carry = Ticks == 1 && Cooldown > Duration{} && Cooldown < Elapsed ? Elapsed - Cooldown : Duration{};
		Cooldown -= std::min(Cooldown, Elapsed);
		Recharge -= std::min(Recharge, Elapsed);

		if (!Intent.TriggerHeld || QueueSize != Timing.QueueSize)
		{
			Rounds = 0;
		}
		QueueSize = Timing.QueueSize;
		const bool ContinueBurst = Rounds && QueueSize > 1 && Rounds < static_cast<u32>(QueueSize);
		if (!Intent.PressId && !(Intent.TriggerHeld && (QueueSize < 0 || ContinueBurst)))
		{
			return {true};
		}
		if (Cooldown > Duration{} || (Intent.PressId && Recharge > Duration{}))
		{
			return Intent.PressId ? RejectMagazineFire(WorkerMagazineFireError::Cooldown) : ActionDecision{true};
		}

		const u32 Round = Intent.PressId && QueueSize > 0 ? 1 :
			std::min(Rounds, std::numeric_limits<u32>::max() - 1) + 1;
		const auto Source = UsesChamber ? WorkerCartridgeSource::Chamber : WorkerCartridgeSource::Magazine;
		const auto Result = EmitCartridge(Step.Pose, Source, Round);
		if (Result.Accepted)
		{
			Rounds = Intent.TriggerHeld ? Round : 0;
			const auto Interval = ShotInterval(Timing, Round);
			Cooldown = Interval - std::min(Interval, Carry);
			Recharge = std::max(Duration{}, Timing.TriggerRecharge);
		}
		return Result;
	}

private:
	static Duration ShotInterval(const WorkerMagazineTiming& Timing, u32 Round) noexcept
	{
		if (Timing.QueueSize == 1 && Timing.SingleShotInterval > Duration{})
		{
			return Timing.SingleShotInterval;
		}
		if (Round <= Timing.OpeningRounds && Timing.OpeningShotInterval > Duration{})
		{
			return Timing.OpeningShotInterval;
		}
		return Timing.ShotInterval;
	}

	WorkerFirearmBinding Binding;
	Duration Cooldown{};
	Duration Recharge{};
	u64 LastTick = 0;
	u32 Rounds = 0;
	s8 QueueSize = 0;
};
}

