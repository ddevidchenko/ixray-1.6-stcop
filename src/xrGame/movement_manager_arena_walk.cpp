#include "StdAfx.h"
#include "movement_manager.h"
#include "movement_manager_space.h"
#include "Multiplayer/ArenaLadderNavigation.h"
#include "Creature.h"
#include "PHMovementControl.h"
#include "ai_space.h"
#include "ai_object_location.h"
#include "detail_path_manager.h"
#include "level_path_manager.h"
#include "restricted_object.h"
#include "../xrPhysics/IPHWorld.h"
#include "../xrPhysics/PHCharacter.h"
#include "../xrPhysics/PhysicsCommon.h"

std::optional<Multiplayer::ArenaNavigation::RoutePose> CMovementManager::ArenaRoutePose() const
{
	return ArenaPose && UsesArenaMovement() && !object().animation_movement_controlled() ? ArenaPose : std::nullopt;
}

bool CMovementManager::MoveArenaStance(CPHMovementControl& Physics, Fvector& Position)
{
	using namespace Multiplayer::ArenaMovement;
	const auto Action = ArenaStance.Action();
	if (!Action)
	{
		return false;
	}
	const auto* Links = ai().ArenaLadderLinks();
	if (!Links || Links->Generation() != ArenaLadder.MapGeneration || !enabled() || !actual() ||
		m_path_type != MovementManager::ePathTypeLevelPath || m_path_state != ePathStatePathVerification ||
		!level_path().actual() || !detail().actual() || !Physics.CanDriveArenaCharacter() ||
		Physics.PhysicsOnlyMode() || object().animation_movement_controlled())
	{
		InvalidateArenaRoute();
		return false;
	}
	if (!ArenaWalkFinished)
	{
		return false;
	}

	auto* Character = Physics.PHCharacter();
	Fvector Feet, Velocity;
	Character->GetPosition(Feet);
	Character->GetVelocity(Velocity);
	const BodySample Sample{physics_world()->StepsNum(), {Feet.x, Feet.y, Feet.z}, Character->HasGroundSupport()};
	const bool AtNode = Links->AtLanding(Action->Vertex, Feet) && restrictions().accessible(Action->Vertex);
	constexpr float SettledSpeed = .05f;
	const bool Settled = _sqr(Velocity.x) + _sqr(Velocity.z) <= _sqr(SettledSpeed);
	const auto State = ArenaStance.Observe(Device.dwTimeGlobal, Sample, AtNode, Settled, [&](RoutePose Target)
	{
		const auto Dimensions = Links->StanceTarget(Action->Vertex, Target, Physics.ArenaStanceBody());
		return Dimensions ? TryChangeNPCStance(Character, *Dimensions) : NPCStance::Result::InvalidDimensions;
	});
	if (State == StanceProgress::Applied || State == StanceProgress::Failed)
	{
		if (strstr(Core.Params, "-mp_route_trace"))
		{
			Msg("MP102 stance: generation=%llu stalker=%u node=%u action=%s result=%s",
				static_cast<unsigned long long>(Links->Generation()), u32(object().ID()), Action->Vertex,
				Action->Pose == RoutePose::Crouching ? "crouch" : "stand",
				State == StanceProgress::Applied ? "applied" : "failed");
		}
	}
	if (State == StanceProgress::Applied)
	{
		ArenaPose = Action->Pose;
		OnArenaStanceChanged();
		InvalidateArenaRoute();
	}
	else if (State == StanceProgress::Failed)
	{
		ReplanArenaRoute(Segment::Stance(Action->Vertex, Action->Pose));
	}
	else if (State == StanceProgress::LostNode)
	{
		ReplanArenaRoute();
	}

	m_speed = 0.f;
	Physics.DriveArenaCharacter(Fvector().set(0.f, 0.f, 0.f));
	Physics.GetPosition(Position);
	apply_collision_hit(&Physics);
	return true;
}

void CMovementManager::MoveArenaWalk(CPHMovementControl& Physics, Fvector& Position)
{
	using namespace Multiplayer::ArenaMovement;

	m_speed = 0.f;
	Position = object().Position();
	if (!Physics.CanDriveArenaCharacter() || object().animation_movement_controlled())
	{
		return;
	}

	auto* Character = Physics.PHCharacter();
	Fvector Feet;
	Character->GetPosition(Feet);
	const u64 Step = physics_world()->StepsNum();
	if (Physics.PhysicsOnlyMode())
	{
		ArenaWalker.BeginWaypoint(Step);
		Position = Feet;
		return;
	}

	const auto& Path = detail().path();
	Fvector Velocity = Fvector().set(0.f, 0.f, 0.f);
	if (enabled() && actual() && m_path_type == MovementManager::ePathTypeLevelPath && m_path_state == ePathStatePathVerification &&
		level_path().actual() && detail().actual() && !ArenaWalkFinished && ArenaNextWaypoint < Path.size())
	{
		float Speed = std::abs(old_desirable_speed());
		if (ArenaPose == RoutePose::Crouching)
		{
			Speed = std::min(Speed, ArenaCrouchSpeed());
		}
		const bool WantsMovement = Speed > EPS_L;
		const bool DoorReady = !WantsMovement || RouteDoorReady(Speed);
		const auto& Target = Path[ArenaNextWaypoint].position;
		const BodySample Sample{Step, {Feet.x, Feet.y, Feet.z}, Character->HasGroundSupport()};
		const auto State = ArenaWalker.Observe(Device.dwTimeGlobal, Sample, {Target.x, Target.y, Target.z}, WantsMovement, DoorReady);

		if (Step != LastArenaWalkSample)
		{
			if (Sample.Grounded && Feet.distance_to_xz_sqr(LastArenaWalkFeet) > _sqr(EPS_L))
			{
				TraceArenaWalk(false);
			}
			LastArenaWalkFeet = Feet;
			LastArenaWalkSample = Step;
		}

		if (State == WalkState::Blocked)
		{
			const u32 From = Path[detail().curr_travel_point_index()].vertex_id;
			ReplanArenaRoute(Segment::Walk(From, Path[ArenaNextWaypoint].vertex_id));
		}
		else if (State == WalkState::Reached)
		{
			const u32 Previous = detail().curr_travel_point_index();
			detail().m_current_travel_point = ArenaNextWaypoint++;
			if (Previous != detail().m_current_travel_point)
			{
				on_travel_point_change(Previous);
			}
			ArenaWalker.BeginWaypoint(Step);
			ArenaWalkFinished = ArenaNextWaypoint == Path.size();
			if (ArenaWalkFinished)
			{
				ArenaStance.Arrive(Device.dwTimeGlobal, Step);
				if (!ArenaStance.Action() && ArenaLadder.NextLink == Multiplayer::ArenaLadders::NoLink)
				{
					m_path_state = ePathStatePathCompleted;
				}
			}
		}
		const bool Continue = State == WalkState::Reached && !ArenaWalkFinished && WantsMovement &&
			RouteDoorReady(Speed);
		if (State == WalkState::Walking || Continue)
		{
			Velocity.sub(Path[ArenaNextWaypoint].position, Feet);
			Velocity.y = 0.f;
			const float Distance = Velocity.magnitude();
			if (Distance > EPS_S)
			{
				const float ApproachSpeed = SteeringSpeed(Speed, Distance, Character->FootRadius(), fixed_step);
				Velocity.mul(ApproachSpeed / Distance);
				m_speed = ApproachSpeed;
			}
		}
	}
	else
	{
		ArenaWalker.BeginWaypoint(Step);
	}

	// The world step applies gravity and static and dynamic collision to this steering request.
	Physics.DriveArenaCharacter(Velocity);
	Physics.GetPosition(Position);
	apply_collision_hit(&Physics);
}
