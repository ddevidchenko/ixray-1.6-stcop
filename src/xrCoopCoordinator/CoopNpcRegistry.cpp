#include "CoopNpcRegistry.h"

#include "CoopLanAdmission.h"

#include <algorithm>

namespace Multiplayer::Coop
{
namespace
{
u16 ObjectOf(const Wire::StalkerCombatantSnapshot& Record) noexcept
{
	return Record.State.Body.ObjectId;
}

double DistanceSquared(const xr_array<f32, 3>& A, const xr_array<f32, 3>& B) noexcept
{
	const auto X = static_cast<double>(A[0]) - B[0];
	const auto Y = static_cast<double>(A[1]) - B[1];
	const auto Z = static_cast<double>(A[2]) - B[2];
	return X * X + Y * Y + Z * Z;
}
}

bool CoopNpcRegistry::Commit(xr_span<const Wire::StalkerCombatantSnapshot> Npcs,
	xr_span<const Wire::CombatantSnapshot> Survivors) noexcept
{
	if (Npcs.size() > Records.size())
	{
		return false;
	}
	decltype(Records) Sorted;
	const auto Next = xr_span(Sorted).first(Npcs.size());
	std::ranges::copy(Npcs, Next.begin());
	std::ranges::sort(Next, {}, ObjectOf);

	for (std::size_t Index = 0; Index < Next.size(); ++Index)
	{
		const auto& Npc = Next[Index];
		const auto& State = Npc.State;
		const auto Slot = State.Body.ObjectId;
		xr_array<u8, Wire::StalkerCombatantRecordSize> Bytes;
		if (State.Participant != CoopNpcParticipant(Slot) || !Wire::EncodeCombatantSnapshot(Npc, Bytes) ||
			(Index != 0 && ObjectOf(Next[Index - 1]) == Slot) || Wire::HasCombatantIdentityConflict(State, Survivors))
		{
			return false;
		}

		const auto* Prior = Find(State.Body);
		if (Prior)
		{
			if ((Prior->IsDead() && !Npc.IsDead()) || Prior->State.BodyProfileId != State.BodyProfileId ||
				Prior->AnimationProfileId != Npc.AnimationProfileId)
			{
				return false;
			}
		}
		else if (Generations && State.Body.Generation <= (*Generations)[Slot])
		{
			return false;
		}
	}

	if (!Next.empty() && !Generations)
	{
		try
		{
			Generations = std::make_unique<SlotGenerations>();
		}
		catch (...)
		{
			return false;
		}
	}
	for (const auto& Npc : Next)
	{
		(*Generations)[ObjectOf(Npc)] = Npc.State.Body.Generation;
	}
	std::ranges::copy(Next, Records.begin());
	Count = Next.size();
	return true;
}

const Wire::StalkerCombatantSnapshot* CoopNpcRegistry::FindSlot(u16 ObjectId) const noexcept
{
	const auto Roster = xr_span(Records).first(Count);
	const auto Found = std::ranges::lower_bound(Roster, ObjectId, {}, ObjectOf);
	return Found != Roster.end() && ObjectOf(*Found) == ObjectId ? &*Found : nullptr;
}

const Wire::StalkerCombatantSnapshot* CoopNpcRegistry::Find(EntityRef Body) const noexcept
{
	const auto* Found = FindSlot(Body.ObjectId);
	return Found && Found->State.Body == Body ? Found : nullptr;
}

std::size_t CoopNpcRegistry::SelectNearby(const xr_array<f32, 3>& Origin, xr_span<Wire::CombatantSnapshot> Output) const noexcept
{
	struct Candidate
	{
		const Wire::StalkerCombatantSnapshot* Record;
		double Distance;
	};
	xr_array<Candidate, Ipc::MaxWorkerStalkers> Candidates;
	const auto Ranked = xr_span(Candidates).first(Count);
	const auto Selected = std::min(Count, Output.size());
	std::ranges::transform(xr_span(Records).first(Count), Ranked.begin(), [&](const auto& Npc) {
		return Candidate{&Npc, DistanceSquared(Npc.State.Position, Origin)};
	});
	std::ranges::partial_sort(Ranked, Ranked.begin() + Selected, [](const Candidate& A, const Candidate& B) {
		return A.Distance < B.Distance || (A.Distance == B.Distance && ObjectOf(*A.Record) < ObjectOf(*B.Record));
	});
	std::ranges::transform(Ranked.first(Selected), Output.begin(), [](const Candidate& Entry) { return *Entry.Record; });
	return Selected;
}
}
