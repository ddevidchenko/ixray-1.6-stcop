#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <optional>
#include <unordered_map>
#include <utility>

namespace Multiplayer
{
struct WorkerCombatant
{
	u16 Id;
	u64 Birth;
	bool operator==(const WorkerCombatant&) const = default;
};

struct WorkerCombatScore
{
	u32 Kills = 0;
	u32 Deaths = 0;
	u32 SelfDeaths = 0;

	s64 Frags() const { return s64(Kills) - SelfDeaths; }
	bool operator==(const WorkerCombatScore&) const = default;
};

// A score belongs to the current registry life. Retirement clears its score;
// a delayed death can still identify its original attacker without crediting a reuse.
class WorkerCombatScores
{
public:
	void Register(WorkerCombatant Combatant, bool Alive)
	{
		auto& Life = Lives[Combatant.Id];
		if (Life.Birth != Combatant.Birth)
		{
			Life = {Combatant.Birth, !Alive, {}, {}};
		}
	}

	void Retire(u16 Id) { Lives.erase(Id); }

	void NoteDamage(WorkerCombatant Victim, std::optional<WorkerCombatant> Attacker)
	{
		if (auto* Life = Find(Victim); Life && !Life->Dead)
		{
			Life->LastAttacker = Attacker;
		}
	}

	std::optional<WorkerCombatant> DeathSource(WorkerCombatant Victim, u16 ReportedId,
		std::optional<WorkerCombatant> Current) const
	{
		const auto* Life = Find(Victim);
		if (Life && Life->LastAttacker && Life->LastAttacker->Id == ReportedId)
		{
			return Life->LastAttacker;
		}
		return Current;
	}

	bool RecordDeath(WorkerCombatant Victim, std::optional<WorkerCombatant> Attacker)
	{
		auto* Life = Find(Victim);
		if (!Life || Life->Dead)
		{
			return false;
		}

		Life->Dead = true;
		++Life->Score.Deaths;
		if (Attacker == Victim)
		{
			++Life->Score.SelfDeaths;
		}
		else if (Attacker)
		{
			if (auto* Killer = Find(*Attacker))
			{
				++Killer->Score.Kills;
			}
		}
		return true;
	}

	std::optional<WorkerCombatScore> Score(WorkerCombatant Combatant) const
	{
		const auto* Life = Find(Combatant);
		return Life ? std::optional(Life->Score) : std::nullopt;
	}

private:
	struct CombatantLife
	{
		u64 Birth = 0;
		bool Dead = false;
		WorkerCombatScore Score;
		std::optional<WorkerCombatant> LastAttacker;
	};

	CombatantLife* Find(WorkerCombatant Combatant)
	{
		return const_cast<CombatantLife*>(std::as_const(*this).Find(Combatant));
	}

	const CombatantLife* Find(WorkerCombatant Combatant) const
	{
		const auto It = Lives.find(Combatant.Id);
		return It != Lives.end() && It->second.Birth == Combatant.Birth ? &It->second : nullptr;
	}

	std::unordered_map<u16, CombatantLife> Lives;
};
}
