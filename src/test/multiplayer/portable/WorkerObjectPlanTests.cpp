#include "../../../xrGame/Multiplayer/WorkerObjectPlan.h"
#include "../../../xrGame/Multiplayer/WorkerObjectRole.h"

#include <array>
#include <cstdio>

namespace WorkerObjectPlanTests
{
namespace
{
using namespace Multiplayer;
using enum WorkerObjectAction;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

bool CheckOrdering()
{
	const std::array Registry{WorkerObjectLink{2, 8}, WorkerObjectLink{8}, WorkerObjectLink{1, 2}};
	const auto Start = PlanWorkerObjects({}, Registry, {});
	const auto Clear = PlanWorkerObjects(Registry, {}, {});
	const auto Unchanged = PlanWorkerObjects(Registry, Registry, {});
	bool Passed = Expect("materialize the registry parent first regardless of ID or input order",
		Start == WorkerObjectPlan{{Spawn, 8}, {Spawn, 2, 8}, {Spawn, 1, 2}});
	Passed &= Expect("remove registry objects from the leaves to the root",
		Clear == WorkerObjectPlan{{Remove, 1}, {Remove, 2}, {Remove, 8}});
	Passed &= Expect("a stable registry has no lifecycle work", Unchanged == WorkerObjectPlan{});

	const std::array NewRegistry{WorkerObjectLink{1, 2}, WorkerObjectLink{2, 3}, WorkerObjectLink{3}};
	const auto Move = PlanWorkerObjects(Registry, NewRegistry, {});
	Passed &= Expect("detach a survivor before retiring its old parent and attach it after its new parent exists",
		Move == WorkerObjectPlan{{Detach, 2}, {Remove, 8}, {Spawn, 3}, {Attach, 2, 3}});
	return Passed;
}

bool CheckReuseAndValidation()
{
	const std::array Registry{WorkerObjectLink{8}, WorkerObjectLink{4, 8}};
	const std::array<u16, 2> Retired{8, 8};
	const auto Replace = PlanWorkerObjects(Registry, Registry, Retired);
	bool Passed = Expect("a reused ID replaces the live object even when the new record has the same parent",
		Replace == WorkerObjectPlan{{Detach, 4}, {Remove, 8}, {Spawn, 8}, {Attach, 4, 8}});

	const std::array LooseChild{WorkerObjectLink{4}};
	Passed &= Expect("a disowned survivor and its old parent's removal retain the same child instance",
		PlanWorkerObjects(Registry, LooseChild, {}) == WorkerObjectPlan{{Detach, 4}, {Remove, 8}});
	Passed &= Expect("a record created and removed between ticks needs no live object",
		PlanWorkerObjects({}, {}, Retired) == WorkerObjectPlan{});

	const std::array Missing{WorkerObjectLink{4, 8}};
	const std::array Duplicate{WorkerObjectLink{8}, WorkerObjectLink{8}};
	const std::array Cycle{WorkerObjectLink{8, 4}, WorkerObjectLink{4, 8}};
	const std::array Self{WorkerObjectLink{8, 8}};
	const std::array Invalid{WorkerObjectLink{LiveObjects::InvalidId}};
	for (const xr_span<const WorkerObjectLink> Bad : {xr_span<const WorkerObjectLink>(Missing),
		xr_span<const WorkerObjectLink>(Duplicate), xr_span<const WorkerObjectLink>(Cycle),
		xr_span<const WorkerObjectLink>(Self), xr_span<const WorkerObjectLink>(Invalid)})
	{
		Passed &= Expect("reject a malformed registry or live graph before issuing any commands",
			!PlanWorkerObjects(Registry, Bad, {}) && !PlanWorkerObjects(Bad, Registry, {}));
	}
	return Passed;
}

bool CheckActorRoles()
{
	using enum WorkerObjectRole;
	bool Passed = Expect("only the worker's explicit registration can project an actor",
		ResolveWorkerObjectRole({.Player = true, .Actor = true, .WorkerOwned = true}) == Survivor &&
		ResolveWorkerObjectRole({.Actor = true, .WorkerOwned = true}) == Survivor &&
		ResolveWorkerObjectRole({.Player = true, .Actor = true}) == Ignored &&
		ResolveWorkerObjectRole({.Actor = true}) == Ignored);
	Passed &= Expect("phantoms and inconsistent ownership cannot create a survivor",
		ResolveWorkerObjectRole({.Phantom = true, .Player = true, .Actor = true, .WorkerOwned = true}) == Ignored &&
		ResolveWorkerObjectRole({.WorkerOwned = true}) == Ignored);
	Passed &= Expect("ordinary worker objects and client-owned records retain their projection rules",
		ResolveWorkerObjectRole({}) == Object && ResolveWorkerObjectRole({.Player = true}) == Ignored &&
		ResolveWorkerObjectRole({.Phantom = true}) == Ignored);
	return Passed;
}
}

bool Run()
{
	const bool Ordering = CheckOrdering();
	const bool Roles = CheckActorRoles();
	if (CheckReuseAndValidation() && Ordering && Roles)
	{
		std::puts("Worker object registry checks passed");
		return true;
	}
	return false;
}
}

