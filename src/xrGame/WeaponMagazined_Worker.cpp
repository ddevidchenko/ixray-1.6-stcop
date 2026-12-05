#include "StdAfx.h"
#include "WeaponMagazined.h"
#include "Actor.h"
#include "Inventory.h"
#include "Level.h"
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

bool CWeaponMagazined::SupportsWorkerCartridge() noexcept
{
	return !IsGrenadeMode() && !cast_weapon_rpg7() && !cast_weapon_rg6() && !cast_weapon_binoculars() &&
		!(cast_weapon_bm16() && GetQueueSize() == 2);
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

ActionDecision CWeaponMagazined::Advance(const WorkerFirearmStep& Step) noexcept
{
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

