#include "StdAfx.h"
#include "WeaponMagazined.h"
#include "Actor.h"
#include "Inventory.h"
#include "Level.h"
#include "RocketLauncher.h"
#include "ai/stalker/ai_stalker.h"
#include "xrServer.h"

using Multiplayer::Coop::ActionDecision;
using Multiplayer::Coop::RejectMagazineFire;
using Multiplayer::Coop::WorkerCartridgeSource;
using Multiplayer::Coop::WorkerFirearmBinding;
using Multiplayer::Coop::WorkerFirearmPose;
using Multiplayer::Coop::WorkerFirearmStep;
using Multiplayer::Coop::WorkerMagazineDuration;
using Multiplayer::Coop::WorkerMagazineFireError;
using Multiplayer::Coop::WorkerMagazineTiming;

bool CWeaponMagazined::IsWorkerFirearmCurrent(const WorkerFirearmBinding& Binding) noexcept
{
	auto* Parent = H_Parent();
	const auto* Shooter = Parent ? Parent->cast_entity_alive() : nullptr;
	auto& Map = Level();
	return Map.IsStandaloneMapWorker() && Map.Server && OnServer() && Local() && !getDestroy() &&
		ID() == Binding.WeaponId && Shooter && Parent->ID() == Binding.Shooter.ObjectId && Parent->Local() &&
		!Parent->getDestroy() && Shooter->g_Alive() && m_pInventory && m_pInventory->ActiveItem() == this &&
		Map.Server->IsWorkerFirearmBindingCurrent(Binding);
}

bool CWeaponMagazined::SupportsPrimaryWorkerCartridge() noexcept
{
	return !IsGrenadeMode() && !cast_weapon_rpg7() && !cast_weapon_rg6() && !cast_weapon_binoculars();
}

bool CWeaponMagazined::SupportsWorkerCartridge() noexcept
{
	return SupportsPrimaryWorkerCartridge() && !(cast_weapon_bm16() && GetQueueSize() == 2);
}

bool CWeaponMagazined::IsWorkerLauncherMode() noexcept
{
	return IsGrenadeMode() || cast_weapon_rg6() || cast_weapon_rpg7();
}

bool CWeaponMagazined::UsesWorkerStalkerFirearm() noexcept
{
	auto* Parent = H_Parent();
	const auto* Stalker = Parent ? Parent->cast_stalker() : nullptr;
	return Stalker && Multiplayer::Coop::UsesWorkerStalkerFirearm(Level().IsStandaloneMapWorker(),
		Multiplayer::ResolveStalkerRole(OnServer(), Stalker->Local()), OnServer() && Local(),
		SupportsPrimaryWorkerCartridge() || IsWorkerLauncherMode());
}

bool CWeaponMagazined::UsesWorkerLiftedFirearm() noexcept
{
	return Multiplayer::Coop::UsesWorkerLiftedFirearm(Level().IsStandaloneMapWorker(), WorkerLifter.has_value(), H_Parent() != nullptr, OnServer() && Local(), SupportsWorkerCartridge());
}

bool CWeaponMagazined::IsWorkerLiftCurrent(const WorkerFirearmBinding& Binding) noexcept
{
	auto* Server = Level().Server;
	return UsesWorkerLiftedFirearm() && Server && !getDestroy() && PPhysicsShell() && ID() == Binding.WeaponId &&
		   IsLiftedBy(Binding.Shooter.ObjectId) && Server->IsWorkerLiftBindingCurrent(Binding);
}

void CWeaponMagazined::LiftForWorker(u16 MonsterId) noexcept
{
	WorkerStalkerFirearm.Reset();
	PreviousWorkerBulletTick.reset();
	WorkerLifter = MonsterId;
}

void CWeaponMagazined::DropWorkerLift() noexcept
{
	if (!WorkerLifter)
	{
		return;
	}
	WorkerStalkerFirearm.Reset();
	PreviousWorkerBulletTick.reset();
	WorkerLifter.reset();
}

bool CWeaponMagazined::RefreshLiftedFireDependencies() noexcept
{
	auto* Shell = PPhysicsShell();
	if (!Shell)
	{
		return false;
	}
	Fmatrix Pose;
	Shell->GetGlobalTransformDynamic(&Pose);
	UpdateWorldFireDependencies(Pose);
	return true;
}

void CWeaponMagazined::CaptureWorkerLiftedMuzzle(const Multiplayer::AuthoritativeMap& Authority, const WorkerFirearmBinding& Binding, u64 Tick) noexcept
{
	if (!IsWorkerLiftCurrent(Binding) || !RefreshLiftedFireDependencies())
	{
		return;
	}
	const Fvector& Origin = get_LastFP();
	const Fvector& Direction = get_LastFD();
	(void)WorkerStalkerFirearm.CapturePose(Authority, {Tick, Binding, {Origin.x, Origin.y, Origin.z}, {Direction.x, Direction.y, Direction.z}}, *this);
}

void CWeaponMagazined::RunWorkerLiftedFirearm(const Multiplayer::AuthoritativeMap& Authority, const WorkerFirearmBinding& Binding) noexcept
{
	(void)WorkerStalkerFirearm.RunWeapons(Authority, Binding, IsWorking());
}

ActionDecision CWeaponMagazined::AdvanceWorkerLiftedFirearm(const WorkerFirearmStep& Step) noexcept
{
	if (WorkerBulletTick || !IsWorkerLiftCurrent(Step.Intent.Binding))
	{
		return RejectMagazineFire(WorkerMagazineFireError::Unavailable);
	}

	const auto& Pose = Step.Pose;
	WorkerBulletTick = Pose.Tick;
	const xr_scope_exit FinishPass([&]
								   { WorkerBulletTick.reset(); });
	const CartridgeAim Aim{
		Fvector().set(Pose.Origin[0], Pose.Origin[1], Pose.Origin[2]),
		Fvector().set(Pose.Direction[0], Pose.Direction[1], Pose.Direction[2])
	};
	AdvanceCartridgeState(std::chrono::duration<f32>(Step.TickDuration).count(), &Aim);
	return {true};
}

bool CWeaponMagazined::ReadyAfterRecharge() noexcept
{
	if (!UsesWorkerStalkerFirearm() && !UsesWorkerLiftedFirearm())
	{
		return Device.GetTimeDeltaSafe(m_iLastShotTime) >= std::floor(m_fLastRechargeTime * 1000.0f);
	}

	const auto* Authority = Level().Server ? Level().Server->WorkerTickAuthority() : nullptr;
	const auto Recharge = WorkerMagazineDuration(std::max(m_fRechargeTime, fOneShotTime));
	return Authority && Recharge && Multiplayer::Coop::WorkerStalkerRechargeReady(*Authority, PreviousWorkerBulletTick, *Recharge);
}

bool CWeaponMagazined::BindWorkerFirearm(const WorkerFirearmBinding& Binding) noexcept
{
	if (!IsWorkerFirearmCurrent(Binding) || !SupportsWorkerCartridge())
	{
		return false;
	}
	if (WorkerFirearm)
	{
		return WorkerFirearm->GetBinding() == Binding;
	}
	const auto Cooldown = WorkerMagazineDuration(std::max(0.f, fShotTimeCounter));
	if (!Cooldown || IsWorking() || IsPending() || GetState() != eIdle || GetNextState() != eIdle)
	{
		return false;
	}
	WorkerFirearm.emplace(Binding, *Cooldown);
	PreviousWorkerBulletTick.reset();
	return true;
}

bool CWeaponMagazined::SampleWorkerMuzzle(const Fmatrix& SolvedOwnerPose, Fvector& Origin) noexcept
{
	// Evaluate the world attachment on every simulation tick, including catch-up ticks in one frame.
	if (!WorkerFirearm || !UpdateWeaponAttachment(&SolvedOwnerPose))
	{
		return false;
	}
	XFORM().transform_tiny(Origin, vLoadedFirePoint);
	return true;
}

void CWeaponMagazined::ReleaseWorkerFirearm(const WorkerFirearmBinding& Binding) noexcept
{
	if (WorkerFirearm && WorkerFirearm->GetBinding() == Binding)
	{
		ReleaseWorkerFirearm();
	}
}

void CWeaponMagazined::ReleaseWorkerFirearm() noexcept
{
	WorkerStalkerFirearm.Reset();
	WorkerProjectileSample.reset();
	WorkerSampledLauncher = false;
	PreviousWorkerBulletTick.reset();
	if (WorkerFirearm)
	{
		fShotTimeCounter = std::chrono::duration<f32>(WorkerFirearm->RemainingCooldown()).count();
		WorkerFirearm.reset();
	}
}

void CWeaponMagazined::OnH_B_Independent(bool JustBeforeDestroy)
{
	ReleaseWorkerFirearm();
	inherited::OnH_B_Independent(JustBeforeDestroy);
}

void CWeaponMagazined::CaptureWorkerStalkerMuzzle(const Multiplayer::AuthoritativeMap& Authority,
	const WorkerFirearmBinding& Binding, u64 Tick, const Fmatrix& SolvedOwnerPose, CAI_Stalker& Shooter) noexcept
{
	if (!UsesWorkerStalkerFirearm() || &Shooter != H_Parent() || !IsWorkerFirearmCurrent(Binding) ||
		!UpdateWeaponAttachment(&SolvedOwnerPose))
	{
		return;
	}

	// Scripted aim and shot effects can query the native fire dependencies.
	UpdateWorldFireDependencies(XFORM());
	const bool Launcher = IsWorkerLauncherMode();
	const Fvector Origin = IsGrenadeMode() ? get_LastFP2() : get_LastFP();
	Fvector LegacyOrigin = Origin;
	Fvector Direction = XFORM().k;
	Shooter.g_fireParams(this, LegacyOrigin, Direction);
	if (WorkerStalkerFirearm.CapturePose(Authority,
		{Tick, Binding, {Origin.x, Origin.y, Origin.z}, {Direction.x, Direction.y, Direction.z}}, *this))
	{
		WorkerSampledLauncher = Launcher;
		WorkerProjectileSample = Launcher ? Level().Server->SampleWorkerProjectile(*this, Tick) : std::nullopt;
	}
}

void CWeaponMagazined::RunWorkerStalkerFirearm(const Multiplayer::AuthoritativeMap& Authority,
	const WorkerFirearmBinding& Binding) noexcept
{
	(void)WorkerStalkerFirearm.RunWeapons(Authority, Binding, IsWorking());
}

bool CWeaponMagazined::CanSpendWorkerProjectile() const noexcept
{
	return !IsMisfire() && AmmoElapsed.MagazineElapsed > 0 &&
		m_magazine.size() == static_cast<std::size_t>(AmmoElapsed.MagazineElapsed) &&
		(IsGrenadeMode() || m_magazine.back().bullet_material_idx != u16(-1));
}

void CWeaponMagazined::SpendWorkerProjectile(const Fvector& Origin, const Fvector& Direction)
{
	if (m_iShotNum < std::numeric_limits<int>::max())
	{
		++m_iShotNum;
	}
	if (IsGrenadeMode())
	{
		m_magazine.pop_back();
		--AmmoElapsed.MagazineElapsed;
	}
	else
	{
		inherited::FireTrace(Origin, Direction);
	}
}

void CWeaponMagazined::OnWorkerProjectileLaunched()
{
	OnShot();
}

ActionDecision CWeaponMagazined::AdvanceWorkerLauncher(const WorkerFirearmStep& Step)
{
	const float Delta = std::chrono::duration<f32>(Step.TickDuration).count();
	fShotTimeCounter = std::max(-Delta, fShotTimeCounter - Delta);
	if (fShotTimeCounter > 0.f)
	{
		return {true};
	}
	if (!AmmoElapsed.MagazineElapsed || (!IsWorking() && !m_bFireSingleShot) ||
		m_bNeedPumpState || (m_iQueueSize > 0 && m_iShotNum >= m_iQueueSize))
	{
		if (!AmmoElapsed.MagazineElapsed && !IsGrenadeMode())
		{
			OnMagazineEmpty();
		}
		StopShooting();
		return {true};
	}

	const auto& Pose = Step.Pose;
	const auto Origin = Fvector().set(Pose.Origin[0], Pose.Origin[1], Pose.Origin[2]);
	const auto Direction = Fvector().set(Pose.Direction[0], Pose.Direction[1], Pose.Direction[2]);
	if (H_Parent()->cast_stalker()->WouldHitFriendly(Origin, Direction, CWeapon::GetFireDispersion(true, true)))
	{
		m_bFireSingleShot = false;
		StopShooting();
		return RejectMagazineFire(WorkerMagazineFireError::Blocked);
	}

	const int PreviousRounds = m_iShotNum;
	if (!WorkerProjectileSample || !Level().Server->CommitWorkerProjectile(*this, *WorkerProjectileSample, Origin, Direction))
	{
		fShotTimeCounter = 0.f;
		return RejectMagazineFire(WorkerMagazineFireError::Unavailable);
	}

	PreviousWorkerBulletTick = Pose.Tick;
	m_bFireSingleShot = false;
	ApplyCartridgeInterval(PreviousRounds);
	m_bStopedAfterQueueFired = m_iQueueSize > 0 && m_iShotNum >= m_iQueueSize;
	OnWorkerProjectileLaunched();

	if (cast_weapon_rg6() && infinite_fire() && AmmoType.MagazineType < m_ammoTypes.size())
	{
		const shared_str Section = READ_IF_EXISTS(pSettings, r_string, m_ammoTypes[AmmoType.MagazineType].c_str(),
			"fake_grenade_name", nullptr);
		if (Section.size())
		{
			cast_rocket_launcher()->SpawnRocket(Section, this);
		}
	}
	if (IsGrenadeMode() || cast_weapon_rpg7())
	{
		StopShooting();
	}
	return {true};
}

ActionDecision CWeaponMagazined::AdvanceWorkerStalkerFirearm(const WorkerFirearmStep& Step) noexcept
{
	if (WorkerBulletTick || !IsWorkerFirearmCurrent(Step.Intent.Binding))
	{
		return RejectMagazineFire(WorkerMagazineFireError::Unavailable);
	}

	if (WorkerSampledLauncher != IsWorkerLauncherMode())
	{
		return RejectMagazineFire(WorkerMagazineFireError::Unavailable);
	}

	auto* Stalker = H_Parent()->cast_stalker();
	if (GetState() == eFire && (!Stalker->CanStartLocalBotFire() || m_pInventory->IsSlotBlocked(this)))
	{
		StopShooting();
		return RejectMagazineFire(WorkerMagazineFireError::Blocked);
	}

	const auto& Pose = Step.Pose;
	WorkerBulletTick = Pose.Tick;
	const xr_scope_exit FinishPass([&] { WorkerBulletTick.reset(); });
	if (WorkerSampledLauncher && GetState() == eFire && GetNextState() == eFire)
	{
		return AdvanceWorkerLauncher(Step);
	}

	const CartridgeAim Aim{
		Fvector().set(Pose.Origin[0], Pose.Origin[1], Pose.Origin[2]),
		Fvector().set(Pose.Direction[0], Pose.Direction[1], Pose.Direction[2])};
	AdvanceCartridgeState(std::chrono::duration<f32>(Step.TickDuration).count(), &Aim);
	return {true};
}

ActionDecision CWeaponMagazined::Advance(const WorkerFirearmStep& Step) noexcept
{
	if (UsesWorkerStalkerFirearm())
	{
		return AdvanceWorkerStalkerFirearm(Step);
	}
	if (UsesWorkerLiftedFirearm())
	{
		return AdvanceWorkerLiftedFirearm(Step);
	}
	if (!WorkerFirearm || WorkerBulletTick || !IsWorkerFirearmCurrent(WorkerFirearm->GetBinding()))
	{
		return RejectMagazineFire(WorkerMagazineFireError::Unavailable);
	}
	if (!SupportsWorkerCartridge())
	{
		return RejectMagazineFire(WorkerMagazineFireError::Unsupported);
	}
	const auto Regular = WorkerMagazineDuration(fOneShotTime);
	const auto Single = WorkerMagazineDuration(std::max(0.f, m_fSingleShootsTimeDelta));
	const auto Opening = WorkerMagazineDuration(std::max(0.f, m_fBaseDispersionedBulletsTimeDelta));
	const auto Recharge = WorkerMagazineDuration(std::max(0.f, m_fRechargeTime));
	if (!Regular || !Single || !Opening || !Recharge)
	{
		return RejectMagazineFire(WorkerMagazineFireError::InvalidStep);
	}
	const WorkerMagazineTiming Timing{GetQueueSize(), *Regular, *Single, *Opening, *Recharge,
		static_cast<u32>(std::max(0, m_iBaseDispersionedBulletsCount))};
	return WorkerFirearm->Advance(Step, Timing, m_bAmmoInChamber,
		[this](const WorkerFirearmPose& Pose, WorkerCartridgeSource Source, u32 Round) noexcept {
			return EmitWorkerCartridge(Pose, Source, Round);
		});
}

ActionDecision CWeaponMagazined::EmitWorkerCartridge(const WorkerFirearmPose& Pose, WorkerCartridgeSource Source,
	u32 Round) noexcept
{
	auto* Parent = H_Parent();
	const auto* Actor = Parent->cast_actor();
	if (IsPending() || GetState() != eIdle || GetNextState() != eIdle || m_bNeedPumpState ||
		!Parent->cast_entity()->g_stateFire() || (Actor && Actor->IsSafemode()) || m_pInventory->IsSlotBlocked(this))
	{
		return RejectMagazineFire(WorkerMagazineFireError::Blocked);
	}

	const bool Chambered = Source == WorkerCartridgeSource::Chamber;
	const auto& Cartridges = Chambered ? m_chamber : m_magazine;
	if (Cartridges.empty())
	{
		return RejectMagazineFire(WorkerMagazineFireError::Empty);
	}
	const auto& Cartridge = Cartridges.back();
	const auto AmmoCount = Chambered ? iAmmoChamberElapsed : AmmoElapsed.MagazineElapsed;
	if (AmmoCount <= 0 || Cartridges.size() != static_cast<std::size_t>(AmmoCount) ||
		Cartridge.param_s.buckShot <= 0 || Cartridge.bullet_material_idx == u16(-1))
	{
		return RejectMagazineFire(WorkerMagazineFireError::Unavailable);
	}

	const auto Origin = Fvector().set(Pose.Origin[0], Pose.Origin[1], Pose.Origin[2]);
	const auto Direction = Fvector().set(Pose.Direction[0], Pose.Direction[1], Pose.Direction[2]);
	if (auto* Stalker = Parent->cast_stalker(); Stalker &&
		Stalker->WouldHitFriendly(Origin, Direction, CWeapon::GetFireDispersion(true, true)))
	{
		return RejectMagazineFire(WorkerMagazineFireError::Blocked);
	}
	if (IsMisfire() || CheckForMisfire())
	{
		return RejectMagazineFire(WorkerMagazineFireError::Misfire);
	}

	const int PreviousRound = m_iShotNum;
	m_iShotNum = static_cast<int>(std::min(Round, static_cast<u32>(std::numeric_limits<int>::max())));
	WorkerBulletTick = Pose.Tick;
	const xr_scope_exit FinishShot([&] {
		WorkerBulletTick.reset();
		m_iShotNum = PreviousRound;
	});
	if (Chambered)
	{
		inherited::FireTraceChamber(Origin, Direction);
	}
	else
	{
		inherited::FireTrace(Origin, Direction);
	}
	return {true};
}

