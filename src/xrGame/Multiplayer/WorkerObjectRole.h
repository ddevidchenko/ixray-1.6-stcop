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
	return Traits.Phantom || Traits.Player ? WorkerObjectRole::Ignored : WorkerObjectRole::Object;
}
}
