#pragma once

#include "AuthoritativeTickPhases.h"
#include <optional>

namespace Multiplayer
{
class WorkerSquadEnemyDistribution
{
public:
	void Request() noexcept { Pending = true; }

	[[nodiscard]] bool TryBegin(std::optional<TickPhaseContext> Phase) noexcept
	{
		if (!Pending || !Phase || Phase->Phase != TickPhase::Decisions || Phase->Tick <= LastPass)
		{
			return false;
		}
		Pending = false;
		LastPass = Phase->Tick;
		return true;
	}

	[[nodiscard]] bool PublishedOn(u64 Tick) const noexcept { return Tick != 0 && LastPass == Tick; }

private:
	bool Pending = false;
	u64 LastPass = 0;
};

template <class Visit, class Select, class Distribute, class Apply>
void RunWorkerSquadEnemySelection(Visit VisitDueStalkers, Select SelectEnemies, Distribute DistributeEnemies, Apply ApplyAssignments)
{
	VisitDueStalkers(SelectEnemies);
	VisitDueStalkers(DistributeEnemies);
	VisitDueStalkers(ApplyAssignments);
}
}
