#pragma once

#include "PerceptionClock.h"

namespace Multiplayer
{
struct WorkerRouteAttempt
{
	u64 Tick;
	u64 Revision;
	u64 Time;
	bool operator==(const WorkerRouteAttempt&) const = default;
};

class WorkerRouteRetry
{
public:
	[[nodiscard]] std::optional<WorkerRouteAttempt> TryBegin(const AuthoritativeMap& Authority,
		const PerceptionClock& Clock, u64 Revision) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		const auto Now = Clock.SimulationTime();
		if (!Phase || Phase->Phase != TickPhase::Prepare || Phase->Tick <= LastPrepare || !Now)
		{
			return std::nullopt;
		}

		LastPrepare = Phase->Tick;
		Active.reset();
		if (Failure && Failure->Revision == Revision && Clock.Elapsed(Failure->Time) < RetryDelay)
		{
			return std::nullopt;
		}

		Failed = false;
		Active = WorkerRouteAttempt{Phase->Tick, Revision, *Now};
		return Active;
	}

	[[nodiscard]] bool Publish(const AuthoritativeMap& Authority, const WorkerRouteAttempt& Attempt,
		u64 CurrentRevision, bool RouteReady) noexcept
	{
		if (Active != Attempt)
		{
			return false;
		}

		Active.reset();
		if (Authority.ActiveTickPhase() != TickPhaseContext{TickPhase::Prepare, Attempt.Tick} ||
			Attempt.Revision != CurrentRevision)
		{
			return false;
		}

		if (RouteReady)
		{
			Failure.reset();
		}
		else if (Failed)
		{
			Failure = Attempt;
		}
		return true;
	}

	void RecordFailure(bool Speculative) noexcept
	{
		if (Active && !Speculative)
		{
			Failed = true;
		}
	}

	// A request changed inside the active attempt belongs to it, including the retry delay after its failure.
	[[nodiscard]] std::optional<WorkerRouteAttempt> Adopt(u64 Revision) noexcept
	{
		if (Active)
		{
			Active->Revision = Revision;
		}
		return Active;
	}
	void Cancel() noexcept { Active.reset(); }
	[[nodiscard]] bool Preparing() const noexcept { return Active.has_value(); }
	[[nodiscard]] std::optional<WorkerRouteAttempt> ActiveAttempt() const noexcept { return Active; }

private:
	static constexpr u32 RetryDelay = 1000;
	std::optional<WorkerRouteAttempt> Active;
	std::optional<WorkerRouteAttempt> Failure;
	u64 LastPrepare = 0;
	bool Failed = false;
};
}
