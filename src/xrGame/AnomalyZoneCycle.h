#pragma once

#include "../xrCore/ScalarTypes.h"

#include <optional>

// Values match CAnomalyZone::EZoneState and the GE_ZONE_STATE_CHANGE payload.
enum class AnomalyZoneState : u8
{
	Idle = 0,
	Awaking,
	Blowout,
	Accumulate,
	Disabled
};

// Durations in milliseconds.
struct AnomalyZoneTiming
{
	u32 Awaking = 0;
	u32 Blowout = 0;
	u32 Accumulate = 0;
	bool BlowoutOnce = false;
};

// State time covered by one advance of a timed state. Each offset in [0, duration] is crossed by
// exactly one advance of the state, independent of how its time is partitioned.
struct AnomalyZoneWindow
{
	u64 From = 0;
	u64 Until = 0;
	bool Ends = false;

	[[nodiscard]] bool Crosses(u64 Offset) const noexcept { return Offset >= From && (Offset < Until || (Ends && Offset == Until)); }
};

struct AnomalyZoneAdvance
{
	AnomalyZoneState State = AnomalyZoneState::Idle;
	AnomalyZoneWindow Window;
	std::optional<AnomalyZoneState> Request;
};

// Authored on/off window, repeating from the zone's spawn time.
class AnomalyZoneSchedule
{
public:
	[[nodiscard]] static std::optional<AnomalyZoneSchedule> Make(u32 Enabled, u32 Disabled, u32 Shift) noexcept
	{
		if (Enabled == 0 || Disabled == 0)
		{
			return std::nullopt;
		}
		return AnomalyZoneSchedule(Enabled, Disabled, Shift);
	}

	// Uses the engine's 32-bit millisecond arithmetic.
	[[nodiscard]] bool IsOn(u32 SinceStart) const noexcept
	{
		return (SinceStart + Shift) % (Enabled + Disabled) < Enabled;
	}

private:
	AnomalyZoneSchedule(u32 EnabledTime, u32 DisabledTime, u32 ShiftTime) noexcept :
		Enabled(EnabledTime), Disabled(DisabledTime), Shift(ShiftTime)
	{
	}

	u32 Enabled;
	u32 Disabled;
	u32 Shift;
};

// Zone cycle timing. The owner requests each transition the cycle reports and applies it with Enter.
// Time past a requested transition carries into the state that request enters.
class AnomalyZoneCycle
{
public:
	explicit AnomalyZoneCycle(const AnomalyZoneTiming& Value) noexcept : Timing(Value) {}

	[[nodiscard]] AnomalyZoneState State() const noexcept { return Current; }
	[[nodiscard]] u64 StateTime() const noexcept { return Time; }
	// Window of the latest advance in the current state.
	[[nodiscard]] const AnomalyZoneWindow& Window() const noexcept { return Latest; }

	[[nodiscard]] AnomalyZoneAdvance Advance(u32 Elapsed, bool Active) noexcept
	{
		Time += Elapsed;
		AnomalyZoneAdvance Result{Current};
		const auto Duration = DurationOf(Current);
		if (Ended || !Duration)
		{
			Latest = {};
			return Result;
		}

		const bool Ends = Time >= *Duration;
		Result.Window = {Reported, Ends ? *Duration : Time, Ends};
		Latest = Result.Window;
		Reported = Result.Window.Until;
		if (Ends)
		{
			Ended = true;
			Result.Request = Request(Successor(Active), *Duration);
		}
		return Result;
	}

	// Starts awaking an idle zone.
	[[nodiscard]] std::optional<AnomalyZoneState> Wake() noexcept
	{
		return Current == AnomalyZoneState::Idle ? Request(AnomalyZoneState::Awaking, Time) : std::nullopt;
	}

	// Moves an idle zone out of its window or a disabled zone into it.
	[[nodiscard]] std::optional<AnomalyZoneState> RequestScheduled(bool On) noexcept
	{
		if (Current == AnomalyZoneState::Idle && !On)
		{
			return Request(AnomalyZoneState::Disabled, Time);
		}
		if (Current == AnomalyZoneState::Disabled && On)
		{
			return Request(AnomalyZoneState::Idle, Time);
		}
		return std::nullopt;
	}

	// Applies a state change. Any other change than the pending request starts from zero.
	void Enter(AnomalyZoneState State) noexcept
	{
		const u64 Carry = Pending && Pending->State == State ? Time - Pending->At : 0;
		Current = State;
		Time = Carry;
		Reported = 0;
		Latest = {};
		Ended = false;
		Pending.reset();
	}

private:
	struct PendingRequest
	{
		AnomalyZoneState State;
		u64 At;
	};

	[[nodiscard]] std::optional<u64> DurationOf(AnomalyZoneState State) const noexcept
	{
		switch (State)
		{
		case AnomalyZoneState::Awaking:
			return Timing.Awaking;
		case AnomalyZoneState::Blowout:
			return Timing.Blowout;
		case AnomalyZoneState::Accumulate:
			return Timing.BlowoutOnce ? 0 : Timing.Accumulate;
		default:
			return std::nullopt;
		}
	}

	[[nodiscard]] AnomalyZoneState Successor(bool Active) const noexcept
	{
		switch (Current)
		{
		case AnomalyZoneState::Awaking:
			return AnomalyZoneState::Blowout;
		case AnomalyZoneState::Blowout:
			return AnomalyZoneState::Accumulate;
		default:
			if (Timing.BlowoutOnce)
			{
				return AnomalyZoneState::Disabled;
			}
			return Active ? AnomalyZoneState::Blowout : AnomalyZoneState::Idle;
		}
	}

	[[nodiscard]] std::optional<AnomalyZoneState> Request(AnomalyZoneState State, u64 At) noexcept
	{
		if (Pending)
		{
			return std::nullopt;
		}
		Pending = PendingRequest{State, At};
		return State;
	}

	AnomalyZoneTiming Timing;
	AnomalyZoneState Current = AnomalyZoneState::Idle;
	u64 Time = 0;
	u64 Reported = 0;
	AnomalyZoneWindow Latest;
	bool Ended = false;
	std::optional<PendingRequest> Pending;
};
