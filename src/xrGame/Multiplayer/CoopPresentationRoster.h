#pragma once

#include "../../xrNetServer/Multiplayer/CombatantSnapshot.h"

#include <algorithm>
#include <cmath>

namespace Multiplayer::Coop
{
enum class CoopReplicaKind
{
	Survivor,
	Stalker,
	Mutant,
};

class ICoopReplicaPresentation
{
public:
	virtual ~ICoopReplicaPresentation() = default;
	virtual bool CanPresent(const Wire::CombatantSnapshot&, bool Existing) noexcept = 0;
	virtual bool SpawnPresentation(const Wire::CombatantSnapshot&) noexcept = 0;
	virtual bool ApplyPresentation(const Wire::CombatantSnapshot&) noexcept = 0;
	virtual bool RetirePresentation(EntityRef, CoopReplicaKind) noexcept = 0;
};

class CoopPresentationRoster
{
public:
	explicit CoopPresentationRoster(ICoopReplicaPresentation& View) noexcept : View(View) {}

	[[nodiscard]] bool ApplyRoster(xr_span<const Wire::CombatantSnapshot> Records, bool Initial) noexcept
	{
		const auto Active = std::ranges::count_if(Slots, [](const Slot& Entry) { return Entry.Ref.IsAssigned(); });
		if (Records.size() > Slots.size() || (Initial ? Active != 0 : static_cast<std::size_t>(Active) != Records.size()))
		{
			return false;
		}
		for (std::size_t Index = 0; Index < Records.size(); ++Index)
		{
			const auto& State = Wire::GetPublicCombatantState(Records[Index]);
			const auto Previous = Records.first(Index);
			if (!CanApply(Records[Index], !Initial) || Wire::HasCombatantIdentityConflict(State, Previous))
			{
				return false;
			}
		}

		if (!Initial)
		{
			return std::ranges::all_of(Records, [&](const auto& Record) { return View.ApplyPresentation(Record); });
		}

		std::size_t Spawned = 0;
		for (const auto& Record : Records)
		{
			if (!Add(Record))
			{
				while (Spawned != 0)
				{
					--Spawned;
					(void)Retire(Wire::GetPublicCombatantState(Records[Spawned]).Body);
				}
				return false;
			}
			++Spawned;
		}
		return true;
	}

	[[nodiscard]] bool Spawn(const Wire::CombatantSnapshot& Snapshot) noexcept
	{
		return CanApply(Snapshot, false) && Add(Snapshot);
	}

	[[nodiscard]] bool ApplyPose(const Wire::CombatantSnapshot& Snapshot) noexcept
	{
		return CanApply(Snapshot, true) && View.ApplyPresentation(Snapshot);
	}

	[[nodiscard]] bool Retire(EntityRef Body) noexcept
	{
		if (!Body.IsAssigned())
		{
			return false;
		}
		const auto Found = std::ranges::find(Slots, Body, &Slot::Ref);
		if (Found == Slots.end() || !View.RetirePresentation(Body, Found->Kind))
		{
			return false;
		}
		*Found = {};
		return true;
	}

	[[nodiscard]] bool NoteMovement(EntityRef Body, const xr_array<f32, 3>& Position) noexcept
	{
		auto Found = std::ranges::find(Slots, Body, &Slot::Ref);
		if (Found == Slots.end() || std::hypot(Position[0] - Found->TracePosition[0], Position[2] - Found->TracePosition[2]) <= .25f)
		{
			return false;
		}
		Found->TracePosition = Position;
		return true;
	}

	// The map owner releases its presentation resources during map teardown.
	void Clear() noexcept { Slots.fill({}); }

private:
	struct Slot
	{
		EntityRef Ref;
		ParticipantId Participant;
		CoopReplicaKind Kind;
		xr_array<f32, 3> TracePosition;
	};

	[[nodiscard]] static CoopReplicaKind KindOf(const Wire::CombatantSnapshot& Snapshot) noexcept
	{
		if (std::holds_alternative<Wire::HumanCombatantSnapshot>(Snapshot))
		{
			return CoopReplicaKind::Survivor;
		}
		if (std::holds_alternative<Wire::StalkerCombatantSnapshot>(Snapshot))
		{
			return CoopReplicaKind::Stalker;
		}
		return CoopReplicaKind::Mutant;
	}

	[[nodiscard]] bool CanApply(const Wire::CombatantSnapshot& Snapshot, bool Existing) noexcept
	{
		const auto& State = Wire::GetPublicCombatantState(Snapshot);
		if (!State.Participant.IsAssigned() || !State.Body.IsAssigned())
		{
			return false;
		}
		const auto Found = std::ranges::find(Slots, State.Body.ObjectId, [](const Slot& Entry) { return Entry.Ref.ObjectId; });
		const bool Matches = Existing
			? Found != Slots.end() && Found->Ref == State.Body && Found->Participant == State.Participant && Found->Kind == KindOf(Snapshot)
			: Found == Slots.end() && std::ranges::find(Slots, State.Participant, &Slot::Participant) == Slots.end();
		return Matches && View.CanPresent(Snapshot, Existing);
	}

	[[nodiscard]] bool Add(const Wire::CombatantSnapshot& Snapshot) noexcept
	{
		const auto Free = std::ranges::find(Slots, EntityRef{}, &Slot::Ref);
		if (Free == Slots.end() || !View.SpawnPresentation(Snapshot))
		{
			return false;
		}
		const auto& State = Wire::GetPublicCombatantState(Snapshot);
		*Free = {State.Body, State.Participant, KindOf(Snapshot), State.Position};
		return true;
	}

	ICoopReplicaPresentation& View;
	xr_array<Slot, MaxCombatants> Slots{};
};
}
