#pragma once

#include "AuthoritativeMap.h"

namespace Multiplayer
{
// The level owns calls to this driver and supplies a monotonic outer timestamp.
class WorkerFixedTickDriver
{
public:
	using Clock = std::chrono::steady_clock;
	using TimePoint = Clock::time_point;
	static constexpr u32 TickMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(FixedStepClock::Period).count();
	static constexpr f32 TickSeconds = std::chrono::duration<f32>(FixedStepClock::Period).count();
	static constexpr float PhysicsSubstepSeconds =
		static_cast<float>(std::chrono::duration<double>(FixedStepClock::Period).count() / PhysicsSubsteps);

	explicit WorkerFixedTickDriver(TimePoint Start) noexcept : LastUpdate(Start)
	{
		(void)Map.Initialize([] { return true; });
	}

	WorkerFixedTickDriver(const WorkerFixedTickDriver&) = delete;
	WorkerFixedTickDriver& operator=(const WorkerFixedTickDriver&) = delete;

	void Stop() noexcept { Map.Stop(); }
	[[nodiscard]] bool IsReady() const noexcept { return Map.IsFixedStepReady(); }
	[[nodiscard]] u64 CompletedTick() const noexcept { return Map.CompletedFixedTick(); }
	[[nodiscard]] const AuthoritativeMap& Authority() const noexcept { return Map; }

	template <class Boundary, class Decisions, class Prepare, class Physics, class Capture, class Weapons, class Resolve, class Publish>
	[[nodiscard]] std::optional<FixedStepClock::Update> Advance(TimePoint Now, bool Paused, Boundary ApplyBoundary,
		Decisions RunDecisions, Prepare PrepareMovement, Physics PhysicsStep, Capture CapturePoses, Weapons RunWeapons,
		Resolve ResolveTick, Publish PublishTick) noexcept
	{
		if (Now < LastUpdate || !IsReady())
		{
			return {};
		}
		if (Paused || WasPaused)
		{
			if (!Map.ResetFixedStepClock())
			{
				return {};
			}
			WasPaused = Paused;
			LastUpdate = Now;
			return FixedStepClock::Update{0, CompletedTick()};
		}

		const auto Elapsed = std::chrono::duration_cast<FixedStepClock::Duration>(Now - LastUpdate);
		const auto Update = Map.TickFixedPhases(Elapsed, [&](TickPhaseContext Phase) {
			switch (Phase.Phase)
			{
			case TickPhase::Boundary:
				if (ApplyBoundary(Phase.Tick))
				{
					return true;
				}
				// A worker boundary may already have applied part of a world batch.
				Map.Stop();
				return false;
			case TickPhase::Decisions: return RunDecisions(Phase.Tick);
			case TickPhase::Prepare: return PrepareMovement(Phase.Tick);
			case TickPhase::Physics: return PhysicsStep(Phase.Tick, Phase.PhysicsSubstep);
			case TickPhase::PoseHistory: return CapturePoses(Phase.Tick);
			case TickPhase::Weapons: return RunWeapons(Phase.Tick);
			case TickPhase::ResolveAndCommit: return ResolveTick(Phase.Tick);
			default: return true;
			}
		}, PublishTick);
		if (!Update || !IsReady())
		{
			return {};
		}
		LastUpdate = Now;
		return Update;
	}

private:
	AuthoritativeMap Map{AuthoritativeMap::TickMode::FixedStep};
	TimePoint LastUpdate;
	bool WasPaused = false;
};
}

