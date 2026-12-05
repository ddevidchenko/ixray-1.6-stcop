#include "CoopActorControls.h"
#include "../../xrNetServer/Multiplayer/SerialSequence.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Multiplayer::Coop
{
namespace
{
constexpr f32 TurnRadians = 2.f * std::numbers::pi_v<f32>;
constexpr f32 AngleUnits = 65536.f / TurnRadians;
}

bool ActorControls::Select(ActorAssignment Assignment, u32 BaselineId) noexcept
{
	if (!Assignment.IsBound() || !BaselineId)
	{
		return false;
	}
	if (Target == Assignment && SelectedBaseline == BaselineId)
	{
		return !TargetRetired;
	}
	if ((Target == Assignment && TargetRetired) ||
		(Target && Target->Peer == Assignment.Peer && !IsSequenceNewer(BaselineId, SelectedBaseline)))
	{
		return false;
	}
	if (Target != Assignment)
	{
		NextSequence = 0;
	}
	Target = Assignment;
	SelectedBaseline = BaselineId;
	AppliedBarrier.reset();
	TargetRetired = false;
	return true;
}

bool ActorControls::CanBind(ActorAssignment Assignment, JoinBarrier Barrier, const ClientCatchUp& CatchUp) const noexcept
{
	return !TargetRetired && Target == Assignment && Barrier.BaselineId == SelectedBaseline && Barrier.BarrierId &&
		CatchUp.GetIdentity() == Assignment.Peer && CatchUp.GetAppliedBarrier() == Barrier;
}

bool ActorControls::Bind(ActorAssignment Assignment, JoinBarrier Barrier, const ClientCatchUp& CatchUp) noexcept
{
	if (!CanBind(Assignment, Barrier, CatchUp))
	{
		return false;
	}
	AppliedBarrier = Barrier;
	return true;
}

bool ActorControls::IsReady(const ClientCatchUp& CatchUp) const noexcept
{
	return Target && AppliedBarrier && CanBind(*Target, *AppliedBarrier, CatchUp);
}

void ActorControls::RetireBody(EntityRef Body) noexcept
{
	if (Target && Target->Body == Body)
	{
		AppliedBarrier.reset();
		TargetRetired = true;
	}
}

void ActorControls::Clear() noexcept
{
	Target.reset();
	AppliedBarrier.reset();
	SelectedBaseline = 0;
	NextSequence = 0;
	TargetRetired = false;
}

std::optional<CapturedActorInput> ActorControls::Capture(const ClientCatchUp& CatchUp, u32 Tick, ActorIntent Intent,
	f32 Yaw, f32 Pitch) noexcept
{
	if (!IsReady(CatchUp) ||
		!std::isfinite(Yaw) || !std::isfinite(Pitch) || Intent.Forward < -127 || Intent.Right < -127 ||
		(Intent.HeldButtons & ~PlayerHeldButtonMask))
	{
		return {};
	}
	constexpr f32 MaxPitch = std::numbers::pi_v<f32> * .5f;
	const auto WrappedYaw = static_cast<u16>(std::lround(std::fmod(Yaw, TurnRadians) * AngleUnits));
	const auto ClampedPitch = static_cast<s16>(std::lround(std::clamp(Pitch, -MaxPitch, MaxPitch) * AngleUnits));
	return CapturedActorInput{*Target, {NextSequence++, Tick, Intent.Forward, Intent.Right, WrappedYaw, ClampedPitch, Intent.HeldButtons}};
}
}
