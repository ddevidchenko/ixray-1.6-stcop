#pragma once

#include "../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace PHCharacterAvoidance
{
inline constexpr u32 ContactLifetimeMs = 250;
inline constexpr u32 PassageDurationMs = 1200;

class WorkerBlockerClock
{
public:
	explicit WorkerBlockerClock(f32 StepSeconds) noexcept
		: ContactLifetime(StepsFor(ContactLifetimeMs, StepSeconds)),
		  PassageDuration(StepsFor(PassageDurationMs, StepSeconds))
	{}

	void BeginContacts() noexcept { Recording = true; }
	void EndContacts() noexcept { Recording = false; }
	void CompleteSubstep() noexcept { ++Completed; }
	[[nodiscard]] u64 CompletedSubsteps() const noexcept { return Completed; }
	[[nodiscard]] u32 ContactSubsteps() const noexcept { return ContactLifetime; }
	[[nodiscard]] u32 PassageSubsteps() const noexcept { return PassageDuration; }

	[[nodiscard]] std::optional<u64> ContactStamp() const noexcept
	{
		// Contacts from the current collision pass become visible on completion.
		return Recording ? std::optional{Completed + 1} : std::nullopt;
	}

private:
	static u32 StepsFor(u32 Milliseconds, f32 Seconds) noexcept
	{
		constexpr u32 Max = (std::numeric_limits<u32>::max)();
		if (!(Seconds > 0.f))
		{
			return Max;
		}
		const double Steps = std::ceil(Milliseconds / (1000. * Seconds));
		return static_cast<u32>(std::clamp<double>(Steps, 1., Max));
	}

	u64 Completed = 0;
	u32 ContactLifetime;
	u32 PassageDuration;
	bool Recording = false;
};

class BlockerTiming
{
public:
	static constexpr u16 InvalidObject = u16(-1);

	void RecordContact(u16 Object, u32 FrameTime, const WorkerBlockerClock* Worker) noexcept
	{
		const auto Stamp = Worker ? Worker->ContactStamp() : std::optional<u64>{FrameTime};
		if (Stamp)
		{
			Contact = Object;
			ContactTime = *Stamp;
		}
	}

	[[nodiscard]] u16 RecentContact(u32 FrameTime, const WorkerBlockerClock* Worker) const noexcept
	{
		const bool Recent = Worker ? WithinSubsteps(*Worker, ContactTime, Worker->ContactSubsteps()) :
			FrameTime - static_cast<u32>(ContactTime) < ContactLifetimeMs;
		return Recent ? Contact : InvalidObject;
	}

	void AllowPassage(u16 Object, u32 FrameTime, const WorkerBlockerClock* Worker) noexcept
	{
		if (Object == RecentContact(FrameTime, Worker))
		{
			Passage = Object;
			PassageTime = Worker ? Worker->CompletedSubsteps() : FrameTime;
		}
	}

	[[nodiscard]] bool AllowsPassage(u16 Other, u32 FrameTime, const WorkerBlockerClock* Worker) const noexcept
	{
		if (Passage == InvalidObject || Other != Passage)
		{
			return false;
		}

		// A collision reads the boundary before its substep, so the final granted substep is included.
		return Worker ? WithinSubsteps(*Worker, PassageTime, Worker->PassageSubsteps()) :
			FrameTime - static_cast<u32>(PassageTime) < PassageDurationMs;
	}

private:
	static bool WithinSubsteps(const WorkerBlockerClock& Worker, u64 Stamp, u32 Lifetime) noexcept
	{
		const u64 Now = Worker.CompletedSubsteps();
		return Now >= Stamp && Now - Stamp < Lifetime;
	}

	u64 ContactTime = 0;
	u64 PassageTime = 0;
	u16 Contact = InvalidObject;
	u16 Passage = InvalidObject;
};
}
