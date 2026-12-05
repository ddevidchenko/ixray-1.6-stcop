#include "../../../xrGame/Multiplayer/WorkerProjectileLifecycle.h"

#include <cstdio>

namespace WorkerProjectileLifecycleTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr WorkerProjectileLaunch Shot{{6, 8}, {7, 9}, {8, 10}, 1};
constexpr WorkerProjectileImpact Contact{{1.f, 2.f, 3.f}, {0.f, 1.f, 0.f}};
constexpr WorkerProjectileImpact LaterContact{{2.f, 3.f, 4.f}, {0.f, 0.f, 1.f}};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckLaunch()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}

	WorkerProjectileLifecycle Projectile;
	int Spent = 0;
	const auto SpendAndRelease = [&] { ++Spent; return true; };
	bool Passed = true;
	const auto Update = Map.TickFixedPhases(40ms, [&](TickPhaseContext Phase) {
		if (Phase.Phase != TickPhase::Weapons)
		{
			Passed &= !Projectile.TryLaunch(Map, Shot, Shot, 60ms, SpendAndRelease);
			return true;
		}
		if (Phase.Tick == 1)
		{
			auto Reused = Shot;
			++Reused.Projectile.Birth;
			auto SwappedLauncher = Shot;
			++SwappedLauncher.Launcher.Birth;
			auto ReusedShooter = Shot;
			++ReusedShooter.Shooter.Birth;
			Passed &= Expect("missing, swapped or recycled objects leave ammo and ownership alone",
				!Projectile.TryLaunch(Map, Shot, {}, 60ms, SpendAndRelease) &&
				!Projectile.TryLaunch(Map, Shot, Reused, 60ms, SpendAndRelease) &&
				!Projectile.TryLaunch(Map, Shot, SwappedLauncher, 60ms, SpendAndRelease) &&
				!Projectile.TryLaunch(Map, Shot, ReusedShooter, 60ms, SpendAndRelease) && Spent == 0);
			Passed &= Expect("a failed release leaves the loaded projectile retryable",
				!Projectile.TryLaunch(Map, Shot, Shot, 60ms, [] { return false; }) && Spent == 0);
			Passed &= Expect("launch commits ammo and release once after post-physics validation",
				Projectile.TryLaunch(Map, Shot, Shot, 60ms, [&] {
					SpendAndRelease();
					Passed &= !Projectile.TryLaunch(Map, Shot, Shot, 60ms, SpendAndRelease);
					return true;
				}) && Spent == 1);
			Passed &= Expect("collision exclusion belongs to the original shooter life",
				Projectile.IgnoresContactWith(Shot.Shooter) &&
				!Projectile.IgnoresContactWith({Shot.Shooter.Id, Shot.Shooter.Birth + 1}));
		}
			if (Phase.Tick == 2)
		{
			WorkerProjectileLifecycle FreshRound;
			Passed &= Expect("a fresh projectile cannot launch using an earlier tick's sample",
				!FreshRound.TryLaunch(Map, Shot, Shot, 60ms, SpendAndRelease) && Spent == 1);
		}
		auto Current = Shot;
		Current.Tick = Phase.Tick;
		Passed &= Expect("duplicate launches cannot replay, even on a later tick",
			!Projectile.TryLaunch(Map, Current, Current, 60ms, SpendAndRelease) && Spent == 1);
		return true;
	}, [](u64) {});
	return Passed && Update && Update->CompletedTick == 2;
}

bool CheckImpact()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}

	WorkerProjectileLifecycle Projectile;
	bool Passed = true;
	int Detonations = 0;
	int TimeoutSamples = 0;
	const auto Sample = [&] { ++TimeoutSamples; return LaterContact; };
	const auto Update = Map.TickFixedPhases(60ms, [&](TickPhaseContext Phase) {
		if (Phase.Phase == TickPhase::Physics && Phase.Tick == 2)
		{
			if (Phase.PhysicsSubstep == 1)
			{
				Passed &= Expect("contact from a reused projectile or with an invalid normal is ignored",
					!Projectile.RecordImpact(Map, {Shot.Projectile.Id, Shot.Projectile.Birth + 1}, Contact) &&
					!Projectile.RecordImpact(Map, Shot.Projectile, {Contact.Position, {}}));
				Passed &= Expect("flight accepts its first physics contact", Projectile.RecordImpact(Map, Shot.Projectile, Contact));
			}
			else
			{
				Passed &= Expect("later substeps cannot overwrite the first contact",
					!Projectile.RecordImpact(Map, Shot.Projectile, LaterContact));
			}
			Passed &= Expect("impact cannot resolve inside the solver", !Projectile.Resolve(Map, Shot.Projectile, Sample));
		}
		else if (Phase.Phase == TickPhase::Weapons && Phase.Tick == 1)
		{
			Passed &= Projectile.TryLaunch(Map, Shot, Shot, 20ms, [] { return true; });
		}
		else if (Phase.Phase == TickPhase::ResolveAndCommit)
		{
			Passed &= !Projectile.Resolve(Map, {Shot.Projectile.Id, Shot.Projectile.Birth + 1}, Sample);
			const auto Impact = Projectile.Resolve(Map, Shot.Projectile, Sample);
			if (Phase.Tick == 2)
			{
				Passed &= Expect("a contact wins over a simultaneously due fuse", Impact == Contact);
				Passed &= !Projectile.Resolve(Map, Shot.Projectile, Sample);
				Detonations += Impact.has_value();
			}
			else
			{
				Passed &= !Impact;
			}
		}
		return true;
	}, [](u64) {});
	return Passed && Update && Expect("only one explosion resolves during catch-up", Detonations == 1 && TimeoutSamples == 0);
}

bool CheckFuse()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	WorkerProjectileLifecycle Projectile;
	bool Passed = true;
	int Samples = 0;
	const auto Update = Map.TickFixedPhases(80ms, [&](TickPhaseContext Phase) {
		if (Phase.Phase == TickPhase::Weapons && Phase.Tick == 1)
		{
			Passed &= Projectile.TryLaunch(Map, Shot, Shot, 25ms, [] { return true; });
		}
		else if (Phase.Phase == TickPhase::ResolveAndCommit)
		{
			const auto Impact = Projectile.Resolve(Map, Shot.Projectile, [&] {
				++Samples;
				return LaterContact;
			});
			Passed &= Expect("the fuse samples the solved projectile on its first due tick",
				Phase.Tick == 3 ? Impact == LaterContact : !Impact);
		}
		return true;
	}, [](u64) {});
	return Passed && Update && Samples == 1;
}
}

bool Run()
{
	bool Passed = CheckLaunch();
	Passed &= CheckImpact();
	Passed &= CheckFuse();
	return Passed;
}
}

