#include "StdAfx.h"
#include "xrServer.h"
#include "ExplosiveRocket.h"
#include "Grenade.h"
#include "Inventory.h"
#include "Level.h"
#include "RocketLauncher.h"
#include "WeaponMagazined.h"
#include "xrServer_Objects_ALife_All.h"

std::optional<xrServer::WorkerLoadedProjectile> xrServer::FindWorkerLoadedProjectile(CWeaponMagazined& Weapon, u64 Tick)
{
	auto* Shooter = Weapon.H_Parent();
	auto* Launcher = Weapon.cast_rocket_launcher();
	auto* Projectile = Launcher ? Launcher->LoadedWorkerProjectile(Weapon) : nullptr;
	auto* Rocket = Projectile ? Projectile->cast_explosive_rocket() : nullptr;
	if (!Shooter || !Rocket || Weapon.getDestroy() || Weapon.object_removed() ||
		!Weapon.UsesWorkerStalkerFirearm() || !Weapon.IsWorkerLauncherMode() ||
		!Weapon.m_pInventory || Weapon.m_pInventory->ActiveItem() != &Weapon)
	{
		return {};
	}

	const auto ShooterLife = WorkerCombatantAt(Shooter->ID(), u64(-1));
	const auto WeaponLife = WorkerCombatantAt(Weapon.ID(), u64(-1));
	const auto ProjectileLife = WorkerCombatantAt(Rocket->ID(), u64(-1));
	auto* WeaponRecord = WeaponLife ? ID_to_entity(WeaponLife->Id) : nullptr;
	auto* ProjectileRecord = ProjectileLife ? ID_to_entity(ProjectileLife->Id) : nullptr;
	if (!ShooterLife || !WeaponRecord || !ProjectileRecord || WeaponRecord->ID_Parent != ShooterLife->Id ||
		ProjectileRecord->ID_Parent != WeaponLife->Id ||
		std::ranges::find(WeaponRecord->children, ProjectileRecord->ID) == WeaponRecord->children.end())
	{
		return {};
	}
	return WorkerLoadedProjectile{
		{*ShooterLife, *WeaponLife, *ProjectileLife, Tick}, *WeaponRecord, *ProjectileRecord, *Launcher, *Rocket};
}

std::optional<Multiplayer::Coop::WorkerProjectileLaunch> xrServer::SampleWorkerProjectile(CWeaponMagazined& Weapon, u64 Tick)
{
	const auto Loaded = FindWorkerLoadedProjectile(Weapon, Tick);
	return Loaded ? std::optional{Loaded->Launch} : std::nullopt;
}

bool xrServer::CommitWorkerProjectile(CWeaponMagazined& Weapon, const Multiplayer::Coop::WorkerProjectileLaunch& Sample,
	const Fvector& Origin, const Fvector& Direction)
{
	using namespace Multiplayer::Coop;
	const auto* Authority = WorkerTickAuthority();
	const auto Loaded = FindWorkerLoadedProjectile(Weapon, Sample.Tick);
	if (!Authority || !Loaded || !Weapon.CanSpendWorkerProjectile())
	{
		return false;
	}
	const auto Fuse = WorkerMagazineDuration(Loaded->Rocket.FuseSeconds());
	const auto Speed = Loaded->Launcher.WorkerLaunchSpeed();
	if (!Fuse || !Multiplayer::Coop::Detail::IsFiniteFirearmValue(Speed) || Speed <= 0.f)
	{
		return false;
	}

	Fmatrix Transform;
	Transform.identity();
	Transform.c = Origin;
	Transform.k = Direction;
	Fvector::generate_orthonormal_basis(Transform.k, Transform.j, Transform.i);
	const auto Velocity = Fvector().mul(Direction, Speed);
	return Loaded->Rocket.WorkerFlight.TryLaunch(*Authority, Sample, Loaded->Launch, *Fuse, [&] {
		if (!UnlinkWorkerChild(Loaded->LauncherRecord, Loaded->ProjectileRecord))
		{
			return false;
		}
		WorkerFlights.push_back(Sample.Projectile);
		Weapon.SpendWorkerProjectile(Origin, Direction);
		Loaded->Rocket.SetInitiator(Sample.Shooter.Id);
		Loaded->Rocket.SetWorkerLaunchParams(Transform, Velocity);
		Loaded->Launcher.ReleaseWorkerProjectile(Loaded->Rocket);
		return true;
	});
}

void xrServer::ResolveWorkerProjectiles()
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority)
	{
		return;
	}

	std::erase_if(WorkerFlights, [&](Multiplayer::WorkerCombatant Life) {
		if (WorkerCombatantAt(Life.Id, u64(-1)) != Life)
		{
			return true;
		}
		auto* Object = Level().Objects.net_Find(Life.Id);
		auto* Rocket = Object ? Object->cast_explosive_rocket() : nullptr;
		if (!Rocket || Rocket->getDestroy() || Rocket->object_removed() || !Rocket->WorkerFlight.GetLaunch())
		{
			return true;
		}

		const auto Shooter = Rocket->WorkerFlight.GetLaunch()->Shooter;
		const u16 Initiator = WorkerCombatantAt(Shooter.Id, u64(-1)) == Shooter ? Shooter.Id : Life.Id;
		Rocket->ResolveWorkerFlight(*Authority, Life, Initiator);
		return false;
	});
}

bool xrServer::ResolveWorkerGrenades()
{
	const auto* Authority = WorkerTickAuthority();
	if (!Authority || !ArmWorkerGrenadeProbe(*Authority))
	{
		return false;
	}

	auto& Objects = Level().Objects;
	WorkerGrenades.clear();
	for (u32 Index = 0; Index < Objects.o_count(); ++Index)
	{
		auto* Grenade = smart_cast<CGrenade*>(Objects.o_get_by_iterator(Index));
		if (Grenade && !Grenade->getDestroy())
		{
			if (const auto Life = WorkerCombatantAt(Grenade->ID(), u64(-1)))
			{
				WorkerGrenades.push_back(*Life);
			}
		}
	}

	// An explosion can destroy other grenades, so each one is found again by its registered life.
	std::ranges::sort(WorkerGrenades, {}, &Multiplayer::WorkerCombatant::Id);
	for (const auto& Life : WorkerGrenades)
	{
		if (WorkerCombatantAt(Life.Id, u64(-1)) != Life)
		{
			continue;
		}
		auto* Object = Level().Objects.net_Find(Life.Id);
		if (auto* Grenade = Object && !Object->getDestroy() ? smart_cast<CGrenade*>(Object) : nullptr)
		{
			if (Grenade->AdvanceWorkerTick(*Authority) && GrenadeProbe)
			{
				GrenadeProbe->ObserveDetonation(*Authority, Life);
			}
		}
	}
	return true;
}
