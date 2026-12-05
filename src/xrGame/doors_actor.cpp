////////////////////////////////////////////////////////////////////////////
//	Created		: 24.06.2009
//	Author		: Dmitriy Iassenev
//	Copyright (C) GSC Game World - 2009
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "doors_actor.h"
#include "doors_manager.h"
#include "doors_door.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "debug_renderer.h"
#include "script_game_object.h" //Alundaio

using doors::actor;
using doors::door;
using doors::doors_type;
using doors::door_state;

float const doors::g_door_length	= 1.1f;
float const doors::g_door_open_time	= 1.4f;

actor::actor						( CAI_Stalker const& object ) :
	m_object					( object )
{
}

actor::~actor						( )
{
	revert_states					( m_open_doors, door_state_closed );
	revert_states					( m_closed_doors, door_state_open );
}

static void on_door_destroy			( doors_type& doors, door& door )
{
	doors_type::iterator const found = std::find( doors.begin(), doors.end(), &door );
	if ( found != doors.end() )
		doors.erase					( found );
}

void actor::on_door_destroy			( door& door )
{
	::on_door_destroy				( m_open_doors, door );
	::on_door_destroy				( m_closed_doors, door );
}

const char* actor::get_name				( ) const
{
	return							m_object.cName().c_str();
}

//Alundaio: add the ability to get lua game object
CScriptGameObject* actor::lua_game_object() const
{
	if (m_object.getDestroy())
		return nullptr;

	return m_object.lua_game_object();
}
//Alundaio: END

void actor::revert_states			( doors_type& doors, door_state const state )
{
	doors_type::const_iterator i		= doors.begin( );
	doors_type::const_iterator const e	= doors.end( );
	for ( ; i != e; ++i ) {
		(*i)->change_state			( this, state );
#ifdef DEBUG
		VERIFY						( !(*i)->check_initiator( this ) );
#endif // #ifdef DEBUG
	}

	doors.resize(0);
}

Fvector const& actor::get_position	( ) const
{
	return						m_object.Position( );
}

bool actor::need_update				( ) const
{
	return						!m_open_doors.empty( ) && !m_closed_doors.empty();
}

#undef min
#undef max

namespace
{
std::optional<door_state> RouteDoorState(const stalker_movement_manager_smart_cover& Movement, const door& Door, float Distance)
{
	const Fmatrix& Matrix = Door.get_matrix();
	const float Open = Movement.is_going_through(Matrix, Door.get_vector(doors::door_state_open), Distance);
	const float Closed = Movement.is_going_through(Matrix, Door.get_vector(doors::door_state_closed), Distance);
	if (Open >= 0.f)
	{
		return Closed >= 0.f && Open < Closed ? doors::door_state_open : doors::door_state_closed;
	}
	return Closed >= 0.f ? std::optional{doors::door_state_open} : std::nullopt;
}

float DoorSweepDistance(const stalker_movement_manager_smart_cover& Movement, const door& Door, float Distance)
{
	Fmatrix Matrix = Door.get_matrix();
	const Fvector& Open = Door.get_vector(doors::door_state_open);
	const Fvector& Closed = Door.get_vector(doors::door_state_closed);
	const Fvector Diagonal = Fvector(Open).sub(Closed);
	const auto Intersection = [&](const Fvector& Vector) {
		const float Result = Movement.is_going_through(Matrix, Vector, Distance);
		return Result == -1.f ? flt_max : Result;
	};

	const float Endpoints = std::min(Intersection(Open), Intersection(Closed));
	Fvector Origin;
	Matrix.transform_tiny(Origin, Closed);
	Matrix.c = Origin;
	return std::min(Intersection(Diagonal), Endpoints);
}
}

class passed_doors_predicate {
public:
	inline			passed_doors_predicate	(
			stalker_movement_manager_smart_cover const& movement,
			actor& actor,
			door_state const state,
			float const danger_distance
		) :
		m_movement				( &movement ),
		m_actor					( &actor ),
		m_state					( state ),
		m_danger_distance		( danger_distance )
	{
	}

	inline	bool	operator()				( door* const door ) const
	{
		if ( door->is_locked(m_state) )
			return				false;

		if (DoorSweepDistance(*m_movement, *door, m_danger_distance) < flt_max)
		{
			return false;
		}

		door->change_state		( m_actor, m_state );
		return					true;
	}

private:
	stalker_movement_manager_smart_cover const*	m_movement;
	actor*										m_actor;
	door_state									m_state;
	float										m_danger_distance;
}; // class passed_doors_predicate

void actor::process_doors			(
		float const average_speed,
		doors_type& processed_doors,
		temp_doors_type const& new_doors,
		door_state const start_state,
		door_state const stop_state
	)
{
	stalker_movement_manager_smart_cover const& movement = m_object.movement();

	float const danger_distance	= average_speed*g_door_open_time;
	processed_doors.erase		(
		std::remove_if(
			processed_doors.begin(),
			processed_doors.end(),
			passed_doors_predicate(movement, *this, stop_state, danger_distance )
		),
		processed_doors.end()
	);

	temp_doors_type::const_iterator i		= new_doors.begin();
	temp_doors_type::const_iterator const e	= new_doors.end();
	for ( ; i != e; ++i )
		(*i)->change_state		( this, start_state );

	size_t const processed_count	= processed_doors.size( );
	processed_doors.insert		( processed_doors.end(), new_doors.begin(), new_doors.end() );
	std::inplace_merge			( processed_doors.begin(), processed_doors.begin() + processed_count, processed_doors.end() );
}

#ifdef DEBUG
bool g_debug_doors = 1;
#endif // #ifdef DEBUG

bool actor::add_new_door			(
		float const average_speed,
		door* const door,
		doors_type const& processed_doors,
		doors_type& locked_doors,
		temp_doors_type& new_doors,
		door_state const state
	)
{
	if ( door->is_locked(state) ) {
#ifdef DEBUG
		if ( g_debug_doors)
			Msg					( "actor[%s] is waiting for the locked door[%s]", get_name(), door->get_name() );
#endif // #ifdef DEBUG
		return					false;
	}

	if ( door->is_blocked(state) ) {
		doors_type::iterator const i	= std::find( locked_doors.begin(), locked_doors.end(), door );
		if ( i == locked_doors.end() ) {
#ifdef DEBUG
			if ( g_debug_doors)
				Msg				( "actor[%s] is waiting for the door[%s] blocked by %s", get_name(), door->get_name(), door->get_initiators_ids().c_str() );
#endif // #ifdef DEBUG
			return				false;
		}

		VERIFY					( std::find( processed_doors.begin(), processed_doors.end(), door ) == processed_doors.end() );
		locked_doors.erase		( i );
		door->change_state		( this, state);
		if ( door->is_blocked(state) ) {
#ifdef DEBUG
			if ( g_debug_doors)
				Msg				( "actor[%s] is waiting for the door[%s] blocked by %s", get_name(), door->get_name(), door->get_initiators_ids().c_str() );
#endif // #ifdef DEBUG
			return				false;
		}
	}

	if ( std::find( processed_doors.begin(), processed_doors.end(), door ) != processed_doors.end() )
		return					true;

	const float DangerDistance = average_speed * g_door_open_time;
	if (DoorSweepDistance(m_object.movement(), *door, DangerDistance) > DangerDistance)
	{
		return true;
	}

	new_doors.push_back			( door );
	return						true;
}

bool actor::update_doors			( doors_type const& detected_doors, float const average_speed )
{
#ifdef DEBUG
	m_detected_doors			= detected_doors;
#endif // #ifdef DEBUG

	stalker_movement_manager_smart_cover const& movement = m_object.movement();

	u32 const detected_doors_count	= (u32)detected_doors.size();
	temp_doors_type				new_doors_to_open( _alloca(detected_doors_count*sizeof(doors_type::value_type)), detected_doors_count );
	temp_doors_type				new_doors_to_close( _alloca(detected_doors_count*sizeof(doors_type::value_type)), detected_doors_count );

	float const check_distance	= average_speed*g_door_open_time + g_door_length;

	for (auto* Door : detected_doors)
	{
		const auto Target = RouteDoorState(movement, *Door, check_distance);
		if (!Target)
		{
			continue;
		}

		const bool Open = *Target == door_state_open;
		if (!add_new_door(average_speed, Door, Open ? m_open_doors : m_closed_doors,
			Open ? m_closed_doors : m_open_doors, Open ? new_doors_to_open : new_doors_to_close, *Target))
		{
			return false;
		}
	}

	process_doors				( average_speed, m_open_doors,   new_doors_to_open,  door_state_open,  door_state_closed );
	process_doors				( average_speed, m_closed_doors, new_doors_to_close, door_state_closed, door_state_open  );

	return						true;
}

bool actor::PrepareWorkerDoors(manager& Doors, const Multiplayer::AuthoritativeMap& Authority,
	const doors_type& Detected, float Speed)
{
	const auto& Movement = m_object.movement();
	const float DangerDistance = Speed * g_door_open_time;
	const float CheckDistance = DangerDistance + g_door_length;
	bool Ready = true;
	for (const auto* Door : Detected)
	{
		const auto Target = RouteDoorState(Movement, *Door, CheckDistance);
		if (Target && DoorSweepDistance(Movement, *Door, DangerDistance) <= DangerDistance)
		{
			Ready &= Doors.RequestWorkerDoor(Authority, *Door, *Target, m_object.ID());
		}
	}
	return Ready;
}

#ifdef DEBUG_DRAW
void actor::render					( ) const
{
#ifdef DEBUG
	CDebugRenderer& renderer	= Level().debug_renderer();
	doors_type::const_iterator	i = m_detected_doors.begin();
	doors_type::const_iterator	e = m_detected_doors.end();
	for ( ; i != e; ++i ) {
		Fmatrix const& matrix	= (*i)->get_matrix();
		Fvector temp;
		matrix.transform_tiny	( temp, (*i)->get_vector(door_state_open) );
		renderer.draw_line(Fidentity, matrix.c, temp, color_xrgb(0, 255, 0));

		matrix.transform_tiny	( temp, (*i)->get_vector(door_state_closed) );
		renderer.draw_line(Fidentity, matrix.c, temp, color_xrgb(255, 0, 0));
	}
#endif
}
#endif // #ifdef DEBUG