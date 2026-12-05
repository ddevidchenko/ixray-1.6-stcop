#include "StdAfx.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "Inventory.h"
#include "antigas.h"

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

void CActor::UpdateWorkerActorFrame()
{
	UpdateActorEquipmentProtection();
	UpdateInventoryOwner(Device.dwTimeDelta);
	if (g_Alive() && character_physics_support()->movement()->CharacterExist())
	{
		// The body rests under native physics until a worker-owned input path supplies movement.
		Fvector Acceleration{};
		g_Physics(Acceleration, 0.f, Device.fTimeDelta);
		g_SetAnimation(mstate_real);

		Fvector CenterPosition;
		Center(CenterPosition);
		feel_touch_update(CenterPosition, Radius());
	}
	m_snd_noise -= .3f * Device.fTimeDelta;
	inherited::UpdateCL();
	m_pPhysics_support->in_UpdateCL();
}
