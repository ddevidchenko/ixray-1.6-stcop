#pragma once

#include "AuthoritativeMap.h"

#include <map>
#include <vector>

namespace Multiplayer
{
enum class WorkerDoorPosition { Open, Closed };

struct WorkerDoorHandle
{
	u16 Id;
	u64 Generation;
	bool operator==(const WorkerDoorHandle&) const = default;
};

struct WorkerDoorMotion
{
	WorkerDoorHandle Door;
	u64 Revision;
	WorkerDoorPosition Target;
	bool operator==(const WorkerDoorMotion&) const = default;
};

struct WorkerDoorRequest
{
	WorkerDoorHandle Door;
	WorkerDoorPosition Target;
	std::optional<u16> Stalker;
};

// A registration owns one solved pose and at most one script motion. Route
// requests last one Prepare pass and share the first requested pose that tick.
class WorkerDoorTransitions
{
public:
	[[nodiscard]] std::optional<WorkerDoorHandle> Register(u16 Id)
	{
		if (Doors.contains(Id))
		{
			return std::nullopt;
		}
		const WorkerDoorHandle Handle{Id, ++NextGeneration};
		Doors.try_emplace(Id, Handle);
		return Handle;
	}

	void Retire(WorkerDoorHandle Door)
	{
		if (Find(Door))
		{
			Doors.erase(Door.Id);
		}
	}

	void SetLocked(WorkerDoorHandle Door, bool Locked) noexcept
	{
		if (auto* Entry = Find(Door); Entry && Entry->Locked != Locked)
		{
			Entry->Locked = Locked;
			Entry->LastUse.reset();
		}
	}

	[[nodiscard]] std::optional<WorkerDoorMotion> Watch(WorkerDoorHandle Door, WorkerDoorPosition Target) noexcept
	{
		auto* Entry = Find(Door);
		if (!Entry)
		{
			return std::nullopt;
		}
		Entry->Goal = Target;
		Entry->Motion = WorkerDoorMotion{Door, ++NextRevision, Target};
		return Entry->Motion;
	}

	[[nodiscard]] bool Request(const AuthoritativeMap& Authority, WorkerDoorHandle Door, WorkerDoorPosition Target, u16 Stalker) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		auto* Entry = Find(Door);
		if (!Phase || Phase->Phase != TickPhase::Prepare || Phase->Tick <= DispatchedTick || !Entry)
		{
			return false;
		}

		const bool Ready = Entry->Confirmed == Target && !Entry->Motion;
		if (Entry->Locked && !Ready)
		{
			return false;
		}
		if (Entry->ClaimTick != Phase->Tick)
		{
			Entry->ClaimTick = Phase->Tick;
			Entry->Claim = WorkerDoorRequest{Door, Target, Stalker};
		}
		return Ready && Entry->Claim->Target == Target;
	}

	[[nodiscard]] bool Blocks(WorkerDoorHandle Door, WorkerDoorPosition Target) const noexcept
	{
		const auto* Entry = Find(Door);
		return Entry && Entry->Claim && Entry->Claim->Target != Target;
	}

	[[nodiscard]] bool Watching(const WorkerDoorMotion& Motion) const noexcept
	{
		const auto* Entry = Find(Motion.Door);
		return Entry && Entry->Motion == Motion;
	}

	template <class Apply>
	[[nodiscard]] bool Dispatch(const AuthoritativeMap& Authority, Apply Use)
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Prepare || Phase->Tick <= DispatchedTick)
		{
			return false;
		}
		DispatchedTick = Phase->Tick;
		std::vector<WorkerDoorRequest> Requests;
		for (auto& Pair : Doors)
		{
			auto& Entry = Pair.second;
			if (Entry.ClaimTick != DispatchedTick)
			{
				Entry.Claim.reset();
			}
			if (Entry.Claim)
			{
				if (!Entry.Restore)
				{
					Entry.Restore = Entry.Goal;
				}
				Requests.push_back(*Entry.Claim);
			}
			else if (Entry.Restore && (Entry.Motion || Entry.Confirmed != Entry.Restore))
			{
				Requests.push_back({Entry.Door, *Entry.Restore, std::nullopt});
			}
			else
			{
				Entry.Restore.reset();
				Entry.LastUse.reset();
			}
		}

		for (const auto& Request : Requests)
		{
			if (Authority.ActiveTickPhase() != Phase)
			{
				break;
			}
			auto* Entry = Find(Request.Door);
			if (!Entry || Entry->Locked || !Entry->Goal)
			{
				continue;
			}
			// Native use toggles a script section. Send once for an unsatisfied
			// goal and wait for a new motion, lock change or claim.
			if (Entry->Goal == Request.Target)
			{
				Entry->LastUse.reset();
			}
			else if (Entry->LastUse != Request.Target)
			{
				Entry->LastUse = Request.Target;
				if (!Use(Request))
				{
					if (auto* Active = Find(Request.Door); Active && Active->LastUse == Request.Target)
					{
						Active->LastUse.reset();
					}
				}
			}
		}
		return true;
	}

	template <class Poll, class Publish>
	[[nodiscard]] bool AfterPhysics(const AuthoritativeMap& Authority, Poll Reached, Publish Confirm)
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || Phase->Tick <= ObservedTick)
		{
			return false;
		}
		ObservedTick = Phase->Tick;

		// Lua can replace a callback or retire a door while its poll runs.
		std::vector<WorkerDoorMotion> Motions;
		for (const auto& Pair : Doors)
		{
			if (const auto& Motion = Pair.second.Motion)
			{
				Motions.push_back(*Motion);
			}
		}
		for (const auto& Motion : Motions)
		{
			if (Authority.ActiveTickPhase() != Phase)
			{
				break;
			}
			if (!Watching(Motion) || !Reached(Motion) || Authority.ActiveTickPhase() != Phase)
			{
				continue;
			}
			if (auto* Entry = Find(Motion.Door); Entry && Entry->Motion == Motion)
			{
				Entry->Confirmed = Motion.Target;
				Entry->Motion.reset();
				Confirm(Motion);
			}
		}
		return true;
	}

private:
	struct Registration
	{
		WorkerDoorHandle Door;
		std::optional<WorkerDoorPosition> Confirmed{};
		std::optional<WorkerDoorPosition> Goal{};
		std::optional<WorkerDoorPosition> Restore{};
		std::optional<WorkerDoorPosition> LastUse{};
		std::optional<WorkerDoorMotion> Motion{};
		std::optional<WorkerDoorRequest> Claim{};
		u64 ClaimTick = 0;
		bool Locked = false;
	};

	[[nodiscard]] Registration* Find(WorkerDoorHandle Door) noexcept
	{
		const auto It = Doors.find(Door.Id);
		return It != Doors.end() && It->second.Door == Door ? &It->second : nullptr;
	}

	[[nodiscard]] const Registration* Find(WorkerDoorHandle Door) const noexcept
	{
		const auto It = Doors.find(Door.Id);
		return It != Doors.end() && It->second.Door == Door ? &It->second : nullptr;
	}

	std::map<u16, Registration> Doors;
	u64 NextGeneration = 0;
	u64 NextRevision = 0;
	u64 DispatchedTick = 0;
	u64 ObservedTick = 0;
};
}
