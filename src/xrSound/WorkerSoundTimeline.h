#pragma once

#include <cstdint>
#include <optional>

enum class WorkerSoundPlaybackEvent
{
	None,
	Pulse,
	Finished,
};

class WorkerSoundTimeline
{
	using Time = std::uint64_t;
	static constexpr Time PulseInterval = 500;

public:
	void Restart(Time Now, Time StartDelay, bool Loop) noexcept
	{
		RequestedAt = Now;
		Delay = StartDelay;
		Looped = Loop;
		StartedAt.reset();
		Active = true;
	}

	void Stop() noexcept
	{
		Active = false;
		StartedAt.reset();
	}

	[[nodiscard]] WorkerSoundPlaybackEvent Advance(Time Now, Time Duration) noexcept
	{
		using enum WorkerSoundPlaybackEvent;
		if (!Active || Now < RequestedAt || Now - RequestedAt < Delay)
		{
			return None;
		}

		if (!StartedAt)
		{
			StartedAt = Now;
			LastPulseAt = Now;
			return Pulse;
		}

		if (Now <= LastPulseAt)
		{
			return None;
		}

		if (!Looped && Elapsed(Now) >= Duration)
		{
			Stop();
			return Finished;
		}

		if (Now - LastPulseAt >= PulseInterval)
		{
			LastPulseAt = Now;
			return Pulse;
		}
		return None;
	}

	[[nodiscard]] Time Elapsed(Time Now) const noexcept
	{
		return StartedAt && Now >= *StartedAt ? Now - *StartedAt : 0;
	}

private:
	std::optional<Time> StartedAt;
	Time RequestedAt = 0;
	Time Delay = 0;
	Time LastPulseAt = 0;
	bool Active = false;
	bool Looped = false;
};

