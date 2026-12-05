#include "StdAfx.h"
#include "Level.h"
#include "Actor.h"
#include "../xrEngine/xr_input.h"
#include "../xrNetServer/Multiplayer/CombatantSnapshot.h"

CActor* CLevel::FindCoopReplica(Multiplayer::EntityRef Body)
{
	if (!Body.IsAssigned())
	{
		return nullptr;
	}
	auto* Object = Objects.net_Find(Body.ObjectId);
	auto* Actor = Object ? Object->cast_actor() : nullptr;
	return Actor && Actor->IsCoopReplica() && Actor->CoopBody() == Body && !Actor->getDestroy() ? Actor : nullptr;
}

bool CLevel::ApplyCoopActorPose(const Multiplayer::Wire::PublicCombatantState& State)
{
	auto* Actor = FindCoopReplica(State.Body);
	return Actor && Actor->ApplyCoopPose(State);
}

bool CLevel::SelectCoopActor(Multiplayer::Coop::ActorAssignment Assignment, u32 BaselineId)
{
	if (!bReady || Server || g_dedicated_server || !CoopControls.Select(Assignment, BaselineId))
	{
		return false;
	}
	if (!CoopControls.IsBound())
	{
		DetachCoopActorInput();
	}
	return true;
}

bool CLevel::BindCoopActor(Multiplayer::Coop::ActorAssignment Assignment, Multiplayer::JoinBarrier Barrier,
	const Multiplayer::ClientCatchUp& CatchUp)
{
	if (!bReady || Server || g_dedicated_server || !pInput || CurrentControlEntity() || CurrentEntity() ||
		!CoopControls.CanBind(Assignment, Barrier, CatchUp))
	{
		return false;
	}
	auto* Actor = FindCoopReplica(Assignment.Body);
	if (!Actor || (CurrentViewEntity() && CurrentViewEntity() != Actor) ||
		!CoopControls.Bind(Assignment, Barrier, CatchUp))
	{
		return false;
	}
	if (!CoopInputAttached)
	{
		f32 Yaw = 0.f;
		f32 Pitch = 0.f;
		Actor->CoopLook(Yaw, Pitch);
		CoopInput.SetLook(Yaw, Pitch);
		SetViewEntity(Actor);
		CoopInput.IR_Capture();
		CoopInputAttached = true;
	}
	return true;
}

std::optional<Multiplayer::Coop::CapturedActorInput> CLevel::CaptureCoopActorInput(
	const Multiplayer::ClientCatchUp& CatchUp, u32 Tick)
{
	const auto Target = CoopControls.Selected();
	if (!CoopInputAttached || !Target || Target->Peer != CatchUp.GetIdentity())
	{
		return {};
	}
	auto* Actor = FindCoopReplica(Target->Body);
	if (!CoopControls.IsReady(CatchUp) || !Actor || CurrentViewEntity() != Actor)
	{
		DetachCoopActorInput();
		return {};
	}
	return CoopControls.Capture(CatchUp, Tick, CoopInput.Intent(), CoopInput.Yaw(), CoopInput.Pitch());
}

void CLevel::DetachCoopActorInput()
{
	if (!CoopInputAttached)
	{
		return;
	}
	CoopInputAttached = false;
	CoopInput.IR_Release();
	if (auto* Viewed = CurrentViewEntity() ? CurrentViewEntity()->cast_actor() : nullptr;
		Viewed && Viewed->IsCoopReplica())
	{
		SetViewEntity(nullptr);
	}
}

void CLevel::ClearCoopActorControl()
{
	DetachCoopActorInput();
	CoopControls.Clear();
}

void CLevel::ForgetCoopReplica(CActor& Actor)
{
	const auto Target = CoopControls.Selected();
	if (Target && Target->Body == Actor.CoopBody())
	{
		DetachCoopActorInput();
		CoopControls.RetireBody(Actor.CoopBody());
	}
}
