#include "StdAfx.h"
#include "PHAICharacter.h"
#include "ExtendedGeom.h"
#include "PHCollideValidator.h"
#include "PHWorld.h"
#include "dcylinder/dCylinder.h"
#include "../xrEngine/GameMtlLib.h"

#include <numeric>

namespace
{
bool HasObstructingContacts(dGeomID Candidate, dGeomID Obstacle, f32 FeetY, bool Mesh, bool ActorObstacle)
{
	xr_array<dContact, 64> Contacts{};
	const int Count = dCollide(Candidate, Obstacle, int(Contacts.size()), &Contacts[0].geom, sizeof(dContact));
	if (Count >= int(Contacts.size()))
	{
		// A full buffer can hide another contact behind the returned ones.
		return true;
	}
	for (int Index = 0; Index < Count; ++Index)
	{
		const auto& Contact = Contacts[Index];
		if (Mesh)
		{
			const auto* Material = GMLibrary().GetMaterialByIdx(u16(Contact.surface.mode));
			if (Material && !NPCStance::BlocksStaticMaterial(Material->Flags.test(SGameMtl::flPassable), ActorObstacle || Material->Flags.test(SGameMtl::flActorObstacle)))
			{
				continue;
			}
		}
		if (NPCStance::BlocksContact(Contact.geom.depth, Contact.geom.normal[1], Contact.geom.pos[1] - FeetY))
		{
			return true;
		}
	}
	return false;
}

bool CollidesWith(dGeomID Candidate, dGeomID Other)
{
	return Other && dGeomIsEnabled(Other) &&
		   (dGeomGetCategoryBits(Candidate) & dGeomGetCollideBits(Other)) &&
		   (dGeomGetCategoryBits(Other) & dGeomGetCollideBits(Candidate));
}

bool OverlapsDynamicGeom(dGeomID Candidate, dGeomID Other, f32 FeetY)
{
	if (!CollidesWith(Candidate, Other))
	{
		return false;
	}
	if (dGeomIsSpace(Other))
	{
		auto Space = reinterpret_cast<dSpaceID>(Other);
		const int Count = dSpaceGetNumGeoms(Space);
		for (int Index = 0; Index < Count; ++Index)
		{
			if (OverlapsDynamicGeom(Candidate, dSpaceGetGeom(Space, Index), FeetY))
			{
				return true;
			}
		}
		return false;
	}
	const auto* Data = retrieveGeomUserData(Other);
	return (!Data || !Data->StanceProbeSensor) && HasObstructingContacts(Candidate, Other, FeetY, false, false);
}
} // namespace

bool CPHObject::StanceProbeBlocked(dGeomID Candidate, f32 FeetY, bool ActorObstacle) const
{
	if (m_flags.test(fl_collision_disable))
	{
		return true;
	}
	const auto Mesh = ph_world->GetMeshGeom();
	if (CPHCollideValidator::DoCollideStatic(*this) && CollidesWith(Candidate, Mesh) &&
		HasObstructingContacts(Candidate, Mesh, FeetY, true, ActorObstacle))
	{
		return true;
	}
	if (m_flags.test(fl_collision_disable_dynamic))
	{
		return false;
	}

	dReal Bounds[6];
	dGeomGetAABB(Candidate, Bounds);
	const Fvector Center{
		std::midpoint(Bounds[0], Bounds[1]), std::midpoint(Bounds[2], Bounds[3]), std::midpoint(Bounds[4], Bounds[5])
	};
	const Fvector Extents{Bounds[1] - Center.x, Bounds[3] - Center.y, Bounds[5] - Center.z};
	qResultVec Nearby;
	g_SpatialSpacePhysic->q_box(Nearby, 0, ESPATIAL_TYPE::PHYSIC, Center, Extents);
	for (const auto& Entry : Nearby)
	{
		auto* Other = Entry->dcast_CPHObject();
		if (Other && Other != this && !Other->m_flags.test(fl_collision_disable) &&
			!Other->m_flags.test(fl_collision_disable_dynamic) && CPHCollideValidator::DoCollide(*this, *Other) &&
			OverlapsDynamicGeom(Candidate, Other->dSpacedGeom(), FeetY))
		{
			return true;
		}
	}
	return false;
}

NPCStance::Result CPHAICharacter::TryChangeStance(NPCStance::Dimensions Target)
{
	using namespace NPCStance;
	if (!b_exist || !ph_world || !ph_world->Exist() || b_non_interactive)
	{
		return Result::Unsupported;
	}
	const bool Ready = !ph_world->Processing() && !ph_world->IsFreezed() && !IsFreezed() && !m_forced_physics_control &&
					   ph_world->GetMeshGeom() && g_SpatialSpacePhysic;
	const StepSample Sample{ph_world->StepsNum(), ph_world->LastCompletedFixedStep(), m_creation_step, Ready, Ready && HasGroundSupport() && !JumpState()};
	Fvector Feet;

	const auto ProbeShape = [&](const Shape& Proposed)
	{
		GetPosition(Feet);
		const f32 CenterY = WheelCenterY(Feet.y, Proposed);
		if (!_valid(Feet) || !std::isfinite(CenterY))
		{
			return true;
		}

		// The static triangle collider expects an ODE body and per-geom data.
		// These are detached from every island, space and simulation callback.
		const auto ProbeBody = dBodyCreate(nullptr);
		const xr_scope_exit DestroyBody([&] { dBodyDestroy(ProbeBody); });
		dBodySetPosition(ProbeBody, Feet.x, CenterY, Feet.z);
		dBodySetRotation(ProbeBody, dBodyGetRotation(m_body));

		const auto Overlaps = [&](dGeomID Primitive, dGeomID Live, std::optional<f32> Offset = {})
		{
			const xr_scope_exit DestroyPrimitive([&]
			{
				dGeomDestroyUserData(Primitive);
				dGeomDestroy(Primitive);
			});
			dGeomCreateUserData(Primitive);
			const auto* LiveData = retrieveGeomUserData(Live);
			dGeomGetUserData(Primitive)->b_static_colide = LiveData->b_static_colide;
			const auto* Material = GMLibrary().GetMaterialByIdx(LiveData->material);
			dGeomID Root = Primitive;
			const xr_scope_exit DestroyTransform([&]
			{
				if (Root != Primitive)
				{
					dGeomDestroy(Root);
				}
			});
			if (Offset)
			{
				Root = dCreateGeomTransform(nullptr);
				dGeomTransformSetCleanup(Root, 0);
				dGeomTransformSetInfo(Root, 1);
				dGeomSetPosition(Primitive, 0.f, *Offset, 0.f);
				dGeomTransformSetGeom(Root, Primitive);
			}
			dGeomSetCategoryBits(Root, dGeomGetCategoryBits(Live));
			dGeomSetCollideBits(Root, dGeomGetCollideBits(Live));
			dGeomSetBody(Root, ProbeBody);
			return StanceProbeBlocked(Root, Feet.y, Material && Material->Flags.test(SGameMtl::flActorObstacle));
		};

		return Overlaps(dCreateSphere(nullptr, Proposed.WheelRadius), m_wheel) ||
			Overlaps(dCreateCylinder(nullptr, Proposed.UpperRadius(), Proposed.ShellLength()), m_shell_transform, Proposed.ShellOffset()) ||
			Overlaps(dCreateSphere(nullptr, Proposed.UpperRadius()), m_hat_transform, Proposed.CylinderHeight);
	};
	const auto CommitShape = [&](const Shape& Proposed)
	{
		const f32 Shift = Proposed.WheelRadius - m_radius;
		if (ObjectRadius() == m_radius)
		{
			SetObjectRadius(Proposed.WheelRadius);
		}
		ApplyCharacterShape(Proposed);
		m_safe_position[1] += Shift;
		if (b_death_pos)
		{
			m_death_position[1] += Shift;
		}
		dBodySetPosition(m_body, Feet.x, WheelCenterY(Feet.y, Proposed), Feet.z);
		for (dGeomID Part : {m_wheel, m_geom_shell, m_hat})
		{
			auto* Data = dGeomGetUserData(Part);
			const bool CollidesWithStatic = Data->b_static_colide;
			dGeomUserDataResetLastPos(Part);
			Data->b_static_colide = CollidesWithStatic;
		}
		for (u16 Index = 0; Index < CPHInterpolation::PH_INTERPOLATION_POINTS; ++Index)
		{
			Fvector Center;
			m_body_interpolation.GetPosition(Center, Index);
			Center.y += Shift;
			m_body_interpolation.SetPosition(Center, Index);
		}
		CPHObject::spatial_move();
	};
	return StanceChange.TryChange(Sample, Target, {m_radius, m_cyl_hight}, ProbeShape, CommitShape);
}

std::optional<NPCStance::Shape> ReadNPCStanceShape(CPHCharacter* Character)
{
	auto* NPC = Character && Character->b_exist ? Character->CastAICharacter() : nullptr;
	return NPC ? std::optional{NPC->ActiveStanceShape()} : std::nullopt;
}

NPCStance::Result TryChangeNPCStance(CPHCharacter* Character, NPCStance::Dimensions Target)
{
	auto* NPC = Character ? Character->CastAICharacter() : nullptr;
	return NPC ? NPC->TryChangeStance(Target) : NPCStance::Result::Unsupported;
}

