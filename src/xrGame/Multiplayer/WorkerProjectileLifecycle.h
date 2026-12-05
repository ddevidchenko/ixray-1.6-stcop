#pragma once

#include "WorkerCombatScores.h"
#include "WorkerFirearmExecution.h"

namespace Multiplayer::Coop
{
struct WorkerProjectileLaunch
{
	WorkerCombatant Shooter;
	WorkerCombatant Launcher;
	WorkerCombatant Projectile;
	u64 Tick;

	bool operator==(const WorkerProjectileLaunch&) const = default;
};

struct WorkerProjectileImpact
{
	xr_array<f32, 3> Position;
	xr_array<f32, 3> Normal;

	bool operator==(const WorkerProjectileImpact&) const = default;
};

// One record belongs to one native projectile object. The caller supplies
// the current registered identities and verifies the native loaded link.
class WorkerProjectileLifecycle
{
public:
	template <class Commit>
	[[nodiscard]] bool TryLaunch(const AuthoritativeMap& Map, const WorkerProjectileLaunch& Sample,
		const std::optional<WorkerProjectileLaunch>& Current, FixedStepClock::Duration Fuse, Commit Apply) noexcept
	{
		const auto Phase = Map.ActiveTickPhase();
		if (Launch || !Phase || Phase->Phase != TickPhase::Weapons || Phase->Tick != Sample.Tick ||
			!Valid(Sample.Shooter) || !Valid(Sample.Launcher) || !Valid(Sample.Projectile) ||
			Sample.Shooter.Id == Sample.Launcher.Id || Sample.Shooter.Id == Sample.Projectile.Id ||
			Sample.Launcher.Id == Sample.Projectile.Id || Current != Sample || Fuse < FixedStepClock::Duration::zero())
		{
			return false;
		}

		constexpr auto Period = FixedStepClock::Period;
		FuseTicks = static_cast<u64>(std::max<s64>(1, Fuse / Period + (Fuse % Period != FixedStepClock::Duration::zero())));
		Launch = Sample;
		// A refused commit leaves the loaded link and ammunition intact.
		if (!Apply())
		{
			Launch.reset();
			return false;
		}
		return true;
	}

	[[nodiscard]] bool CanRecordImpact(const AuthoritativeMap& Map, WorkerCombatant Current) const noexcept
	{
		const auto Phase = Map.ActiveTickPhase();
		return Phase && Phase->Phase == TickPhase::Physics && IsFlying(Current, Phase->Tick) && !Contact;
	}

	[[nodiscard]] bool RecordImpact(const AuthoritativeMap& Map, WorkerCombatant Current, WorkerProjectileImpact Impact) noexcept
	{
		if (!CanRecordImpact(Map, Current) || !Normalize(Impact))
		{
			return false;
		}
		Contact = Impact;
		return true;
	}

	template <class Sample>
	[[nodiscard]] std::optional<WorkerProjectileImpact> Resolve(const AuthoritativeMap& Map, WorkerCombatant Current,
		Sample SampleFuse) noexcept
	{
		const auto Phase = Map.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::ResolveAndCommit || !IsFlying(Current, Phase->Tick))
		{
			return {};
		}
		if (!Contact)
		{
			if (Phase->Tick - Launch->Tick < FuseTicks)
			{
				return {};
			}
			auto Impact = SampleFuse();
			if (!Normalize(Impact))
			{
				return {};
			}
			Contact = Impact;
		}
		Resolved = true;
		return Contact;
	}

	[[nodiscard]] const std::optional<WorkerProjectileLaunch>& GetLaunch() const noexcept { return Launch; }
	[[nodiscard]] bool HasResolved() const noexcept { return Resolved; }
	[[nodiscard]] bool IgnoresContactWith(WorkerCombatant Other) const noexcept
	{
		return Launch && Launch->Shooter == Other;
	}

private:
	[[nodiscard]] static bool Valid(WorkerCombatant Life) noexcept
	{
		return Life.Id != InvalidObjectId && Life.Birth != 0;
	}

	[[nodiscard]] bool IsFlying(WorkerCombatant Current, u64 Tick) const noexcept
	{
		return Launch && !Resolved && Launch->Projectile == Current && Tick > Launch->Tick;
	}

	[[nodiscard]] static bool Normalize(WorkerProjectileImpact& Impact) noexcept
	{
		if (!std::ranges::all_of(Impact.Position, Detail::IsFiniteFirearmValue) ||
			!std::ranges::all_of(Impact.Normal, Detail::IsFiniteFirearmValue))
		{
			return false;
		}
		const auto Length = std::hypot(static_cast<f64>(Impact.Normal[0]), static_cast<f64>(Impact.Normal[1]),
			static_cast<f64>(Impact.Normal[2]));
		if (Length == 0.0)
		{
			return false;
		}
		for (auto& Component : Impact.Normal)
		{
			Component = static_cast<f32>(Component / Length);
		}
		return true;
	}

	std::optional<WorkerProjectileLaunch> Launch;
	std::optional<WorkerProjectileImpact> Contact;
	u64 FuseTicks = 0;
	bool Resolved = false;
};
}
