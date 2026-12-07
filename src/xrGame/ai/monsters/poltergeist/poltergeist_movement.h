#pragma once

#include "../control_path_builder.h"

class CPoltergeist;
class CCreature;

class CPoltergeisMovementManager : public CControlPathBuilder {
	typedef CControlPathBuilder inherited;

	CPoltergeist	*m_monster;

public:
					CPoltergeisMovementManager	(CPoltergeist *monster) : inherited((CCreature*)monster), m_monster(monster) {}
	virtual			~CPoltergeisMovementManager	(){}

	virtual	void	move_along_path				(CPHMovementControl *movement_control, Fvector &dest_position, float time_delta);

	[[nodiscard]] bool FliesWithoutBody() const override;
	void FlyWorkerRoute(bool Follow) override;
	[[nodiscard]] Fvector FlightPosition() const override { return CalculateRealPosition(); }

			Fvector	CalculateRealPosition		() const;

private:
	// Glides the hidden poltergeist along its route for Seconds, on frames and on worker ticks alike.
	void Glide(float Seconds);
};

