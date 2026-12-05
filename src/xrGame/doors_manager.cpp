////////////////////////////////////////////////////////////////////////////
//	Created		: 23.06.2009
//	Author		: Dmitriy Iassenev
//	Copyright (C) GSC Game World - 2009
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "doors_manager.h"
#include "GameObject.h"
#include "PhysicObject.h"
#include "Level.h"
#include "xrServer.h"
#include "doors_door.h"
#include "doors_actor.h"
#include "ai/stalker/ai_stalker.h"

using doors::actor;
using doors::manager;
using doors::door;

namespace
{
Multiplayer::WorkerDoorPosition ToWorkerDoorPosition(doors::door_state State)
{
	return State == doors::door_state_open ? Multiplayer::WorkerDoorPosition::Open : Multiplayer::WorkerDoorPosition::Closed;
}
}

manager::manager					( Fbox const& bounding_box ) :
	m_doors					( bounding_box, 2.f, 512, 2048 )
{
}

manager::~manager					( )
{
	VERIFY2					( m_doors.empty(), make_string<const char*>("there are %d still registered doors", m_doors.size()) );
}

door* manager::register_door		( CPhysicObject& object )
{
	std::optional<Multiplayer::WorkerDoorHandle> Handle;
	if (g_pGameLevel && Level().IsStandaloneMapWorker())
	{
		Handle = WorkerTransitions.Register(object.ID());
		if (!Handle)
		{
			Msg("! Worker door %u is already registered", unsigned(object.ID()));
			return nullptr;
		}
	}
	auto Result = xr_make_unique<door>(&object);
	if (Handle)
	{
		Result->Worker = Handle;
		WorkerDoors.try_emplace(object.ID(), Result.get(), *Handle);
	}
	door* const result		= Result.release();
	m_doors.insert			( result );
	return					result;
}

void manager::unregister_door		( door*& door )
{
	if (!door)
	{
		return;
	}
	if (door->Worker)
	{
		WorkerTransitions.Retire(*door->Worker);
		WorkerDoors.erase(door->Worker->Id);
	}
	m_doors.remove			( door );
	xr_delete				( door );
}

bool manager::actualize_doors_state	( actor& actor, float const average_speed )
{
	float const radius		= average_speed*g_door_open_time + g_door_length;
	Fvector const& position	= actor.get_position();
	//check_bug_door			( );
	m_doors.nearest			( position, radius, m_nearest_doors );
	//check_bug_door			( );
	if (Level().IsStandaloneMapWorker())
	{
		const auto* Server = Level().Server;
		const auto* Authority = Server ? Server->WorkerTickAuthority() : nullptr;
		return Authority && actor.PrepareWorkerDoors(*this, *Authority, m_nearest_doors, average_speed);
	}
	if ( m_nearest_doors.empty() && !actor.need_update() )
		return				true;

	return					actor.update_doors( m_nearest_doors, average_speed );
}

void manager::on_door_is_open		( door* door )
{
	if (door && !door->Worker)
	{
		door->on_change_state(door_state_open);
	}
}

void manager::on_door_is_closed		( door* door )
{
	if (door && !door->Worker)
	{
		door->on_change_state(door_state_closed);
	}
}

bool manager::is_door_locked		( door const* door ) const
{
	return					door->is_locked( doors::door_state_open ) || door->is_locked( doors::door_state_closed );
}

void manager::lock_door				( door* const door )
{
	door->lock				( );
	if (door->Worker)
	{
		WorkerTransitions.SetLocked(*door->Worker, true);
	}
}

void manager::unlock_door			( door* const door )
{
	door->unlock			( );
	if (door->Worker)
	{
		WorkerTransitions.SetLocked(*door->Worker, false);
	}
}

bool manager::is_door_blocked		( door* const door ) const
{
	return					door->is_blocked(door_state_open) || door->is_blocked(door_state_closed);
}

manager::WorkerDoorBinding* manager::FindWorkerDoor(Multiplayer::WorkerDoorHandle Handle)
{
	const auto It = WorkerDoors.find(Handle.Id);
	return It != WorkerDoors.end() && It->second.Handle == Handle ? &It->second : nullptr;
}

bool manager::RequestWorkerDoor(const Multiplayer::AuthoritativeMap& Authority, const door& Door, door_state Target, u16 Stalker)
{
	return Door.Worker && WorkerTransitions.Request(Authority, *Door.Worker, ToWorkerDoorPosition(Target), Stalker);
}

bool manager::WorkerDoorBlocks(const door& Door, door_state Target) const
{
	return Door.Worker && WorkerTransitions.Blocks(*Door.Worker, ToWorkerDoorPosition(Target));
}

void manager::WatchWorkerDoor(door& Door, door_state Target, std::function<bool()> Reached)
{
	if (!Door.Worker)
	{
		return;
	}
	if (auto* Binding = FindWorkerDoor(*Door.Worker))
	{
		Binding->Motion = WorkerTransitions.Watch(*Door.Worker, ToWorkerDoorPosition(Target));
		Binding->Reached = std::move(Reached);
	}
}

bool manager::DispatchWorkerDoors(const Multiplayer::AuthoritativeMap& Authority)
{
	return WorkerTransitions.Dispatch(Authority, [this](const Multiplayer::WorkerDoorRequest& Request) {
		auto* Binding = FindWorkerDoor(Request.Door);
		if (!Binding || Binding->Native->m_object.getDestroy())
		{
			return false;
		}

		CScriptGameObject* Initiator = nullptr;
		if (Request.Stalker)
		{
			auto* Object = Level().Objects.net_Find(*Request.Stalker);
			auto* Stalker = Object ? Object->cast_stalker() : nullptr;
			if (!Stalker || Stalker->getDestroy() || Stalker->object_removed() || !Stalker->g_Alive())
			{
				return false;
			}
			Initiator = Stalker->lua_game_object();
		}
		Binding->Native->UseWorkerDoor(Initiator);
		return true;
	});
}

bool manager::ConfirmWorkerDoors(const Multiplayer::AuthoritativeMap& Authority)
{
	return WorkerTransitions.AfterPhysics(Authority, [this](const Multiplayer::WorkerDoorMotion& Motion) {
		const auto* Binding = FindWorkerDoor(Motion.Door);
		if (!Binding || Binding->Motion != Motion || Binding->Native->m_object.getDestroy() ||
			Binding->Native->m_object.object_removed())
		{
			return false;
		}

		// The Lua poll can replace itself or unregister the native door.
		const auto Reached = Binding->Reached;
		return Reached && Reached();
	}, [this](const Multiplayer::WorkerDoorMotion& Motion) {
		auto* Binding = FindWorkerDoor(Motion.Door);
		if (Binding && Binding->Motion == Motion)
		{
			Binding->Motion.reset();
			Binding->Reached = {};
			Binding->Native->on_change_state(Motion.Target == Multiplayer::WorkerDoorPosition::Open ? door_state_open : door_state_closed);
		}
	});
}
