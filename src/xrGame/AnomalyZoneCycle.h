#pragma once

#include "../xrCore/ScalarTypes.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>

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
	// Zone time this advance spent in the state. Time past a transition goes to the entered state.
	u32 Elapsed = 0;
	std::optional<AnomalyZoneState> Request;
};

// Zone time in milliseconds. Each instant is advanced at most once, whichever driver reads it.
class AnomalyZoneClock
{
public:
	explicit AnomalyZoneClock(u64 Start) noexcept : Latest(Start) {}

	// Instant of the latest advance, or the start.
	[[nodiscard]] u64 Time() const noexcept { return Latest; }

	// Time since the previous advance, or nothing when Now is not a later instant.
	[[nodiscard]] std::optional<u32> Advance(u64 Now) noexcept
	{
		if (Now <= Latest)
		{
			return std::nullopt;
		}
		const u64 Elapsed = Now - Latest;
		Latest = Now;
		return static_cast<u32>(std::min<u64>(Elapsed, (std::numeric_limits<u32>::max)()));
	}

private:
	u64 Latest;
};

// Authored on/off window, repeating from the zone's start time.
class AnomalyZoneSchedule
{
public:
	[[nodiscard]] static std::optional<AnomalyZoneSchedule> Make(u32 Enabled, u32 Disabled, u32 Shift, u64 Start) noexcept
	{
		if (Enabled == 0 || Disabled == 0)
		{
			return std::nullopt;
		}
		return AnomalyZoneSchedule(Enabled, Disabled, Shift, Start);
	}

	[[nodiscard]] bool IsOn(u64 Now) const noexcept
	{
		const u64 SinceStart = Now - std::min(Now, Start);
		return (SinceStart + Shift) % (u64{Enabled} + Disabled) < Enabled;
	}

private:
	AnomalyZoneSchedule(u32 EnabledTime, u32 DisabledTime, u32 ShiftTime, u64 StartTime) noexcept :
		Enabled(EnabledTime), Disabled(DisabledTime), Shift(ShiftTime), Start(StartTime)
	{
	}

	u32 Enabled;
	u32 Disabled;
	u32 Shift;
	u64 Start;
};

// Fixed-interval pulses for one object in a zone. A pulse is due at each full interval since contact.
// An update takes at most two pulses; older backlog is dropped without shifting the phase.
class AnomalyZoneExposure
{
public:
	static constexpr u64 MaxPulses = 2;

	explicit AnomalyZoneExposure(u64 Contact = 0) noexcept : Last(Contact) {}

	[[nodiscard]] u32 Take(u64 Now, u32 Interval) noexcept
	{
		if (Interval == 0 || Now < Last || Now - Last < Interval)
		{
			return 0;
		}
		const u64 Due = (Now - Last) / Interval;
		Last += Due * Interval;
		return static_cast<u32>(std::min(Due, MaxPulses));
	}

private:
	u64 Last;
};

struct AnomalyZoneLift
{
	bool Release = false;
	bool Lift = false;

	[[nodiscard]] bool operator==(const AnomalyZoneLift&) const = default;
};

// Telekinetic lift cadence of a gravitational zone in zone time. Lifted objects are released once Hold has
// passed in a period and the next period lifts again. A backlog lifts once and keeps the phase.
class AnomalyZoneLiftCadence
{
public:
	AnomalyZoneLiftCadence(u32 HoldTime, u32 PauseTime) noexcept : Hold(HoldTime), Period(u64{HoldTime} + PauseTime) {}

	[[nodiscard]] AnomalyZoneLift Advance(u32 Elapsed) noexcept
	{
		if (Period == 0)
		{
			return {true, true};
		}
		Time += Elapsed;
		AnomalyZoneLift Result{Time >= Hold, Time >= Period};
		Time %= Period;
		return Result;
	}

private:
	u64 Hold;
	u64 Period;
	u64 Time = 0;
};

// Zone cycle timing. The owner requests each transition the cycle reports and applies it with Enter.
// Time past a requested transition carries into the state that request enters.
class AnomalyZoneCycle
{
public:
	// Bounds the entries of zero-length states on one advance.
	static constexpr u32 MaxEntriesPerAdvance = 4;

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
		if (Ended)
		{
			Latest = {};
			return Result;
		}
		if (!Duration)
		{
			Latest = {};
			Result.Elapsed = Attribute(Time);
			return Result;
		}

		const bool Ends = Time >= *Duration;
		Result.Window = {Reported, Ends ? *Duration : Time, Ends};
		Latest = Result.Window;
		Result.Elapsed = Attribute(Result.Window.Until);
		if (Ends)
		{
			Ended = true;
			Result.Request = Request(Successor(Active), *Duration);
		}
		return Result;
	}

	// Advances and hands each step to HandleStep. An owner that enters a request from Request continues in
	// the entered state on the same advance, at most MaxEntriesPerAdvance times; a deferred owner gets one step.
	template <class HandleStep, class RequestState>
	void AdvanceThrough(u32 Elapsed, bool Active, HandleStep&& Handle, RequestState&& Request)
	{
		AnomalyZoneAdvance Step = Advance(Elapsed, Active);
		for (u32 Entries = 0;;)
		{
			Handle(std::as_const(Step));
			if (!Step.Request)
			{
				return;
			}
			Request(*Step.Request);
			if (Pending || ++Entries == MaxEntriesPerAdvance)
			{
				return;
			}
			Step = Advance(0, Active);
		}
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

	// Reports state time up to Until and returns the part not reported before.
	[[nodiscard]] u32 Attribute(u64 Until) noexcept
	{
		const u64 Fresh = Until - Reported;
		Reported = Until;
		return static_cast<u32>(std::min<u64>(Fresh, (std::numeric_limits<u32>::max)()));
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
