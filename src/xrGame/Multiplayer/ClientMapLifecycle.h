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
	[[nodiscard]] ClientMapOpenResult Open(ClientMapAssignment, auto, auto, auto)
	{
		return ClientMapOpenResult::InvalidState;
	}

	[[nodiscard]] bool PrepareRendering(auto)
	{
		return false;
	}

	[[nodiscard]] bool AttachPresentation(auto)
	{
		return false;
	}

	[[nodiscard]] bool Close(auto)
	{
		return false;
	}
};
}
