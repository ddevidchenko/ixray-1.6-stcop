#pragma once

namespace Multiplayer
{
struct ClientMapAssignment
{
	const char* Name;
	const char* Version;
};

enum class ClientMapOpenResult
{
	Opened,
	InvalidAssignment,
	MapNotFound,
	VersionMismatch,
	LoadFailed,
	PhysicsFailed,
	InvalidState,
};

// One level instance owns an attempted resource load. Change maps using a new level instance.
class ClientMapLifecycle
{
public:
	[[nodiscard]] ClientMapOpenResult Open(ClientMapAssignment Assignment, auto Load, auto StartPhysics, auto Release)
	{
		if (State != Phase::Empty)
		{
			return ClientMapOpenResult::InvalidState;
		}
		if (!Assignment.Name || !*Assignment.Name || !Assignment.Version || !*Assignment.Version)
		{
			return ClientMapOpenResult::InvalidAssignment;
		}

		const auto Result = Load(Assignment);
		if (Result != ClientMapOpenResult::Opened)
		{
			if (Result == ClientMapOpenResult::LoadFailed)
			{
				State = Phase::Closed;
				Release();
			}
			return Result;
		}
		if (!StartPhysics())
		{
			State = Phase::Closed;
			Release();
			return ClientMapOpenResult::PhysicsFailed;
		}
		State = Phase::Loaded;
		return ClientMapOpenResult::Opened;
	}

	[[nodiscard]] bool PrepareRendering(auto Prepare)
	{
		if (State != Phase::Loaded)
		{
			return false;
		}
		Prepare();
		State = Phase::Prepared;
		return true;
	}

	[[nodiscard]] bool AttachPresentation(auto Attach)
	{
		if (State != Phase::Prepared)
		{
			return false;
		}
		Attach();
		State = Phase::Attached;
		return true;
	}

	[[nodiscard]] bool Close(auto Release)
	{
		if (State == Phase::Empty || State == Phase::Closed)
		{
			return false;
		}
		State = Phase::Closed;
		Release();
		return true;
	}

private:
	enum class Phase { Empty, Loaded, Prepared, Attached, Closed };
	Phase State = Phase::Empty;
};
}
