#include "StdAfx.h"
#include "poltergeist_movement.h"
#include "poltergeist.h"
#include "../../../detail_path_manager.h"
#include "../../../Multiplayer/PoltergeistFlight.h"
#include "../../../Multiplayer/WorkerFixedTickDriver.h"

void CPoltergeisMovementManager::move_along_path(CPHMovementControl *movement_control, Fvector &dest_position, float time_delta)
{
	if (!m_monster->is_hidden()) {
		inherited::move_along_path(movement_control, dest_position, time_delta);
		return;
	}

	Glide(time_delta);
	m_monster->Position()	= CalculateRealPosition();
	dest_position			= m_monster->Position();
}

bool CPoltergeisMovementManager::FliesWithoutBody() const
{
	return m_monster->MovesHidden();
}

void CPoltergeisMovementManager::FlyWorkerRoute(bool Follow)
{
	if (Follow)
	{
		Glide(Multiplayer::WorkerFixedTickDriver::TickSeconds);
	}
	else
	{
		m_speed = 0.f;
	}
}

void CPoltergeisMovementManager::Glide(float Seconds)
{
	const auto& Path = detail().path();
	if (!enabled() || path_completed() || Path.empty() || detail().completed(m_monster->m_current_position, true))
	{
		m_speed = 0.f;
		return;
	}

	const Fvector& From = m_monster->m_current_position;
	const u32 Previous = detail().curr_travel_point_index();
	const auto Step = Multiplayer::GlideAlongRoute({From.x, From.y, From.z}, Previous, static_cast<u32>(Path.size()),
		old_desirable_speed(), Seconds, [&Path](u32 Index) {
			const Fvector& Point = Path[Index].position;
			return Multiplayer::CreatureSteeringPoint{Point.x, Point.y, Point.z};
		});

	detail().m_current_travel_point = Step.Cursor;
	if (Step.Cursor != Previous)
	{
		on_travel_point_change(Previous);
	}
	m_speed = Step.Speed;
	m_monster->m_current_position.set(Step.Position.X, Step.Position.Y, Step.Position.Z);
}

Fvector CPoltergeisMovementManager::CalculateRealPosition() const
{
	Fvector ret_val = m_monster->m_current_position;
	ret_val.y += m_monster->m_height;
	return (ret_val);
}
