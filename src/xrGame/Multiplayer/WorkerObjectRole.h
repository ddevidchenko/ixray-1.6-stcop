#pragma once

namespace Multiplayer
{
enum class WorkerObjectRole { Ignored, Object, Survivor };

struct WorkerObjectTraits
{
	bool Phantom = false;
	bool Player = false;
	bool Actor = false;
	bool WorkerOwned = false;
};

inline constexpr WorkerObjectRole ResolveWorkerObjectRole(WorkerObjectTraits Traits)
{
	if (Traits.Phantom)
	{
		return WorkerObjectRole::Ignored;
	}
	if (Traits.WorkerOwned)
	{
		return Traits.Actor ? WorkerObjectRole::Survivor : WorkerObjectRole::Ignored;
	}
	return Traits.Player || Traits.Actor ? WorkerObjectRole::Ignored : WorkerObjectRole::Object;
}
}
