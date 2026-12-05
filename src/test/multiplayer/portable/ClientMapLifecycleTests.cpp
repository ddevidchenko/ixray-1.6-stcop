#include "../../../xrGame/Multiplayer/ClientMapLifecycle.h"

#include <cstdio>
#include <string>
#include <string_view>

namespace ClientMapLifecycleTests
{
namespace
{
using namespace Multiplayer;

constexpr ClientMapAssignment Assignment{"mp_coop_source", "1.0"};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

struct Fixture
{
	ClientMapLifecycle Lifecycle;
	ClientMapOpenResult LoadResult = ClientMapOpenResult::Opened;
	bool PhysicsAvailable = true;
	std::string Calls;

	ClientMapOpenResult Open(ClientMapAssignment Map = Assignment)
	{
		return Lifecycle.Open(Map, [&](ClientMapAssignment Requested) {
			Calls += 'L';
			if (Requested.Name != std::string_view(Assignment.Name))
			{
				return ClientMapOpenResult::MapNotFound;
			}
			if (Requested.Version != std::string_view(Assignment.Version))
			{
				return ClientMapOpenResult::VersionMismatch;
			}
			return LoadResult;
		}, [&] {
			Calls += 'P';
			return PhysicsAvailable;
		}, [&] { Calls += 'X'; });
	}

	bool Prepare() { return Lifecycle.PrepareRendering([&] { Calls += 'R'; }); }
	bool Attach() { return Lifecycle.AttachPresentation([&] { Calls += 'A'; }); }
	bool Close() { return Lifecycle.Close([&] { Calls += 'X'; }); }
};

bool CheckOpenAndClose()
{
	Fixture Map;
	bool Passed = Expect("presentation cannot start on an empty map",
		!Map.Attach() && !Map.Prepare() && !Map.Close() && Map.Calls.empty());
	Passed &= Expect("assigned map opens resources and physics without registering presentation",
		Map.Open() == ClientMapOpenResult::Opened && Map.Calls == "LP" && !Map.Attach() &&
		Map.Open() == ClientMapOpenResult::InvalidState);
	Passed &= Expect("render preparation and presentation each run once in order",
		Map.Prepare() && !Map.Prepare() && Map.Attach() && !Map.Attach() && Map.Calls == "LPRA");
	Passed &= Expect("the level releases its map once, then refuses work for the retired instance",
		Map.Close() && !Map.Close() && !Map.Prepare() && !Map.Attach() &&
		Map.Open() == ClientMapOpenResult::InvalidState && Map.Calls == "LPRAX");
	Fixture Next;
	Passed &= Expect("a fresh level can reopen the same assignment",
		Next.Open() == ClientMapOpenResult::Opened && Next.Prepare() && Next.Attach() && Next.Close() && Next.Calls == "LPRAX");
	return Passed;
}

bool CheckFailuresAndCancellation()
{
	Fixture Rejected;
	bool Passed = Expect("invalid assignments cause no resource changes",
		Rejected.Open({nullptr, "1.0"}) == ClientMapOpenResult::InvalidAssignment &&
		Rejected.Open({Assignment.Name, ""}) == ClientMapOpenResult::InvalidAssignment && Rejected.Calls.empty());
	Passed &= Expect("missing maps and mismatched versions are resolved before acquiring resources",
		Rejected.Open({"missing", "1.0"}) == ClientMapOpenResult::MapNotFound &&
		Rejected.Open({Assignment.Name, "9.0"}) == ClientMapOpenResult::VersionMismatch &&
		!Rejected.Close() && Rejected.Calls == "LL");
	Passed &= Expect("cancellation after resources open prevents later render or input activation",
		Rejected.Open() == ClientMapOpenResult::Opened && Rejected.Close() && !Rejected.Prepare() && !Rejected.Attach() &&
		!Rejected.Close() && Rejected.Calls == "LLLPX");

	Fixture Prepared;
	Passed &= Expect("cancellation during the gap between upload and readiness never registers presentation",
		Prepared.Open() == ClientMapOpenResult::Opened && Prepared.Prepare() && Prepared.Close() &&
		!Prepared.Attach() && Prepared.Calls == "LPRX");

	Fixture LoadFailure;
	LoadFailure.LoadResult = ClientMapOpenResult::LoadFailed;
	Passed &= Expect("a partial resource load unwinds exactly once without starting physics",
		LoadFailure.Open() == ClientMapOpenResult::LoadFailed && !LoadFailure.Close() &&
		LoadFailure.Open() == ClientMapOpenResult::InvalidState && LoadFailure.Calls == "LX");

	Fixture PhysicsFailure;
	PhysicsFailure.PhysicsAvailable = false;
	Passed &= Expect("a physics failure unwinds the open map without registering presentation",
		PhysicsFailure.Open() == ClientMapOpenResult::PhysicsFailed && !PhysicsFailure.Prepare() && !PhysicsFailure.Attach() &&
		!PhysicsFailure.Close() && PhysicsFailure.Calls == "LPX");
	return Passed;
}
}

bool Run()
{
	const bool OpenAndClose = CheckOpenAndClose();
	if (!CheckFailuresAndCancellation() || !OpenAndClose)
	{
		return false;
	}
	std::puts("Client map lifecycle checks passed");
	return true;
}
}
