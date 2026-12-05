////////////////////////////////////////////////////////////////////////////
//	Created		: 23.06.2009
//	Author		: Dmitriy Iassenev
//	Copyright (C) GSC Game World - 2009
////////////////////////////////////////////////////////////////////////////

#ifndef DOORS_MANAGER_H_INCLUDED
#define DOORS_MANAGER_H_INCLUDED

#include "quadtree.h"
#include "doors.h"
#include "Multiplayer/WorkerDoorTransitions.h"

#include <functional>

class CPhysicObject;

namespace doors {

class actor;
class door;

class manager {
public:
	manager(const manager& other) = delete;
	manager& operator=(const manager& other) = delete;
				manager					( Fbox const& bounding_box );
				~manager				( );
	door*		register_door			( CPhysicObject& object );
	void		unregister_door			( door*& door );
	void		on_door_is_open			( door* door );
	void		on_door_is_closed		( door* door );
	bool		is_door_locked			( door const* door ) const;
	void		lock_door				( door* door );
	void		unlock_door				( door* door );
	bool		is_door_blocked			( door* door ) const;

public:
	bool		actualize_doors_state	( actor& npc, float average_speed );
	void WatchWorkerDoor(door& Door, door_state Target, std::function<bool()> Reached);
	[[nodiscard]] bool DispatchWorkerDoors(const Multiplayer::AuthoritativeMap& Authority);
	[[nodiscard]] bool ConfirmWorkerDoors(const Multiplayer::AuthoritativeMap& Authority);
	[[nodiscard]] bool WorkerDoorBlocks(const door& Door, door_state Target) const;

private:
	friend class doors::actor;
	[[nodiscard]] bool RequestWorkerDoor(const Multiplayer::AuthoritativeMap& Authority,
		const door& Door, door_state Target, u16 Stalker);

	struct WorkerDoorBinding
	{
		door* Native;
		Multiplayer::WorkerDoorHandle Handle;
		std::optional<Multiplayer::WorkerDoorMotion> Motion{};
		std::function<bool()> Reached{};
	};
	[[nodiscard]] WorkerDoorBinding* FindWorkerDoor(Multiplayer::WorkerDoorHandle Handle);
	Multiplayer::WorkerDoorTransitions WorkerTransitions;
	xr_map<u16, WorkerDoorBinding> WorkerDoors;
	void		open_door				( door* door );
	void		close_door				( door* door );
//	void		check_bug_door			( ) const;

private:
	typedef CQuadTree<door>				doors_tree_type;

private:
	doors_tree_type	m_doors;
	doors_type		m_nearest_doors;
}; // class manager

} // namespace doors

#endif // #ifndef DOORS_MANAGER_H_INCLUDED