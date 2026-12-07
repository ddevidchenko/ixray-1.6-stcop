#include "StdAfx.h"
#include "Actor.h"
#include "ActorEffector.h"
#include "Level.h"
#include "../xrEngine/CameraBase.h"
#include "../xrEngine/CameraManager.h"
#include "../xrPhysics/phvalide.h"
#include "../xrNetServer/Multiplayer/CombatantSnapshot.h"

#include <cmath>
#include <numbers>

namespace
{
constexpr f32 WireAngleRadians = (2.f * std::numbers::pi_v<f32>) / 65536.f;
}

void CActor::SetCoopReplica(Multiplayer::EntityRef Body)
{
	Role = RuntimeRole::CoopReplica;
	ReplicaBody = Body;
}

void CActor::CoopLook(f32& Yaw, f32& Pitch) const
{
	Yaw = r_torso.yaw;
	Pitch = r_torso.pitch;
}

bool CActor::ApplyCoopPose(const Multiplayer::Wire::PublicCombatantState& State)
{
	using namespace Multiplayer::Wire;
	if (!IsCoopReplica() || ReplicaBody != State.Body)
	{
		return false;
	}
	Fvector Position;
	Position.set(State.Position[0], State.Position[1], State.Position[2]);
	Fvector Velocity;
	Velocity.set(State.Velocity[0], State.Velocity[1], State.Velocity[2]);
	if (!_valid(Position) || !valid_pos(Position) || !_valid(Velocity) || State.AimPitch < -16384 || State.AimPitch > 16384 ||
		(State.Stance != SnapshotStance::Standing && State.Stance != SnapshotStance::Crouched))
	{
		return false;
	}

	r_model_yaw = State.BodyYaw * WireAngleRadians;
	r_model_yaw_dest = r_model_yaw;
	r_model_yaw_delta = 0.f;
	r_torso = SRotation(State.AimYaw * WireAngleRadians, State.AimPitch * WireAngleRadians, 0.f);
	unaffected_r_torso = r_torso;
	XFORM().rotateY(-r_model_yaw);
	XFORM().c = Position;

	mstate_old = mstate_real;
	mstate_real = State.Stance == SnapshotStance::Crouched ? mcCrouch : 0u;
	const f32 Forward = XFORM().k.dotproduct(Velocity);
	const f32 Right = XFORM().i.dotproduct(Velocity);
	constexpr f32 MovementThreshold = .1f;
	if (std::abs(Forward) >= MovementThreshold)
	{
		mstate_real |= Forward > 0.f ? mcFwd : mcBack;
	}
	if (std::abs(Right) >= MovementThreshold)
	{
		mstate_real |= Right > 0.f ? mcRStrafe : mcLStrafe;
	}
	if (State.Flags & SnapshotSprinting)
	{
		mstate_real |= mcSprint;
	}
	spatial_move();
#ifdef XR_MP_BUILD
	ReplicaWeapon.SetProfile(State.WeaponProfileId);
#endif
	return true;
}

f32 CActor::HudHealth() const noexcept
{
#ifdef XR_MP_BUILD
	if (IsCoopReplica())
	{
		if (const auto Health = Level().CoopHudHealth(CoopBody()))
		{
			return *Health;
		}
	}
#endif
	return GetfHealth();
}

void CActor::UpdateCoopReplicaFrame()
{
	CObject::UpdateCL();
	const bool Viewed = Level().CurrentViewEntity() == this;
	setVisible(!Viewed);
	g_SetAnimation(mstate_real);
	if (!Viewed)
	{
		return;
	}

	Device.hudViewportData.ActorHealth = HudHealth();
	Fvector Eye = Position();
	Eye.y += CameraHeight();
	auto* Camera = cam_FirstEye();
	Camera->Set(-r_torso.yaw, r_torso.pitch, 0.f);
	Fvector Noise{};
	Camera->Update(Eye, Noise);
	Cameras().UpdateFromCamera(Camera);
	Cameras().ApplyDevice(Device.fViewportNear);
}
