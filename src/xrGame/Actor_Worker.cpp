#include "StdAfx.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "CharacterPhysicsSupport.h"
#include "Inventory.h"
#include "WeaponMagazined.h"
#include "antigas.h"
#include "Level.h"
#include "../xrNetServer/Multiplayer/CoopWorkerGameplay.h"

#include <algorithm>
#include <numbers>

void CActor::UpdateActorEquipmentProtection()
{
	const auto ProtectionAt = [this](u16 Slot) -> IAntigas* {
		auto* Item = inventory().ItemFromSlot(Slot);
		return Item ? smart_cast<IAntigas*>(Item) : nullptr;
	};
	auto* Protection = ProtectionAt(HELMET_SLOT);
	if (!Protection)
	{
		Protection = ProtectionAt(OUTFIT_SLOT);
	}
	if (Protection)
	{
		Protection->OnUpdate(this, Position());
	}
}

void CActor::UpdateActorPhysicsAndEquipment(u32 Delta)
{
	UpdateArtefactsOnBeltAndOutfit();
	m_pPhysics_support->in_shedule_Update(Delta);
}

void CActor::SyncWorkerPhysicsPose() noexcept
{
	auto* Movement = character_physics_support()->movement();
	if (Movement->CharacterExist())
	{
		Movement->GetCharacterPosition(Position());
		spatial_move();
	}
}

Multiplayer::Coop::Ipc::ActorSnapshot CActor::SampleWorkerActor(u32 Tick, std::optional<u32> LastAppliedInput) noexcept
{
	auto* Movement = character_physics_support()->movement();
	Fvector Velocity{};
	if (Movement->CharacterExist())
	{
		Movement->GetCharacterVelocity(Velocity);
	}
	const auto& Condition = conditions();
	const auto Normalize = [](f32 Value) { return std::clamp(Value, 0.f, 1.f); };
	const Multiplayer::Coop::SurvivorConditions Personal{Normalize(Condition.GetPower()), Normalize(Condition.GetRadiation()),
		Normalize(Condition.GetSatiety()), Normalize(Condition.GetThirst())};
	return {Tick, {Position().x, Position().y, Position().z}, {Velocity.x, Velocity.y, Velocity.z},
		r_torso.yaw, r_torso.pitch, LastAppliedInput, g_Alive(), Normalize(Condition.GetHealth()), Personal};
}

bool CActor::SampleWorkerMuzzle(CWeaponMagazined& Weapon, Fvector& Origin, Fvector& Direction) noexcept
{
	if (!character_physics_support()->movement()->CharacterExist())
	{
		return false;
	}
	Direction = WorkerAimDirection();
	return Weapon.SampleWorkerMuzzle(XFORM(), Origin);
}

Fvector CActor::WorkerAimDirection() const noexcept
{
	Fvector Direction;
	Direction.setHP(r_torso.yaw, r_torso.pitch);
	return Direction;
}

Multiplayer::RestraintView CActor::WorkerViewToward(const Fvector& Point) noexcept
{
	Fvector Eye = Position();
	Eye.y += CameraHeight();
	Multiplayer::RestraintView View;
	Fvector().sub(Point, Eye).getHP(View.Yaw, View.Pitch);
	return View;
}

void CActor::FaceWorker(f32 Yaw, f32 Pitch) noexcept
{
	r_model_yaw = angle_normalize(Yaw);
	r_model_yaw_dest = r_model_yaw;
	r_model_yaw_delta = 0.f;
	r_torso = SRotation(r_model_yaw, Pitch, 0.f);
	unaffected_r_torso = r_torso;
	const Fvector CurrentPosition = Position();
	XFORM().rotateY(-r_model_yaw);
	XFORM().c = CurrentPosition;
}

bool CActor::PrepareWorkerMovement(const std::optional<Multiplayer::UserCommand>& Input, f32 TickSeconds) noexcept
{
	Restraint.Expire([](u16 Holder) {
		const auto* Monster = smart_cast<CEntity*>(Level().Objects.net_Find(Holder));
		return Monster && Monster->g_Alive();
	});
	if (!Ready() || m_holder || !character_physics_support()->movement()->CharacterExist())
	{
		return false;
	}
	Fvector Acceleration{};
	mstate_old = mstate_real;
	mstate_real &= ~mcAnyMove;
	if (Restraint.Holder())
	{
		// The holder ignores the survivor's input and turns it toward its look point.
		const auto View = Restraint.Turn({r_torso.yaw, r_torso.pitch}, TickSeconds);
		FaceWorker(View.Yaw, View.Pitch);
	}
	else if (Input)
	{
		constexpr f32 RadiansPerUnit = (2.f * std::numbers::pi_v<f32>) / 65536.f;
		FaceWorker(Input->Yaw * RadiansPerUnit, Input->Pitch * RadiansPerUnit);

		if (!conditions().IsCantWalk() && !conditions().IsCantWalkWeight() && !IsTalking())
		{
			const auto Move = Input->GetMove();
			if (Input->Forward)
			{
				mstate_real |= Input->Forward > 0 ? mcFwd : mcBack;
			}
			if (Input->Right)
			{
				mstate_real |= Input->Right > 0 ? mcRStrafe : mcLStrafe;
			}
			Acceleration.set(Move.Right, 0.f, Move.Forward);
			XFORM().transform_dir(Acceleration);
			Acceleration.mul(m_fWalkAccel);
		}
	}
	g_Physics(Acceleration, 0.f, TickSeconds);
	g_SetAnimation(mstate_real);
	return true;
}

void CActor::UpdateWorkerActorFrame()
{
	UpdateActorEquipmentProtection();
	UpdateInventoryOwner(Device.dwTimeDelta);
	if (g_Alive() && character_physics_support()->movement()->CharacterExist())
	{
		Fvector CenterPosition;
		Center(CenterPosition);
		feel_touch_update(CenterPosition, Radius());
	}
	m_snd_noise -= .3f * Device.fTimeDelta;
	inherited::UpdateCL();
	m_pPhysics_support->in_UpdateCL();
}
