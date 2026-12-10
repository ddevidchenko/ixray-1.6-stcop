#pragma once

#include "WorkerAnimationPlayback.h"

namespace Multiplayer
{
enum class WorkerMutantVisibility : u8
{
	Visible,
	Cloaked,
	Hidden,
};

struct WorkerNativeMutantPose
{
	xr_array<f32, 3> Position{};
	f32 BodyYaw = 0.f;
	f32 BodyPitch = 0.f;
	f32 BodyRoll = 0.f;
	f32 AimYaw = 0.f;
	f32 AimPitch = 0.f;
	WorkerMutantVisibility Visibility = WorkerMutantVisibility::Visible;
	bool Alive = true;
	bool Airborne = false;
	bool AnimationDriven = false;
	u32 TransformRevision = 0;
	bool Scripted = false;
	WorkerAnimationPlayback Script;
	WorkerAnimationPlayback Global;
	WorkerAnimationPlayback Legs;
	WorkerAnimationPlayback Torso;
};
}
