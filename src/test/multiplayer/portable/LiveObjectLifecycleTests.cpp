#include "../../../xrGame/Multiplayer/LiveObjectLifecycle.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>

namespace LiveObjectLifecycleTests
{
namespace
{
using namespace Multiplayer::LiveObjects;

struct Record
{
	u16 Id;
	bool CanSpawn = true;
};

struct Object
{
	Object* Parent = nullptr;
	bool Destroying = false;
};

class Store
{
public:
	Object* Find(u16 Id)
	{
		auto It = Objects.find(Id);
		return It == Objects.end() ? nullptr : &It->second;
	}

	Object* Spawn(Record& Entry)
	{
		Trace += 'S';
		return Entry.CanSpawn ? &Objects.try_emplace(Entry.Id).first->second : nullptr;
	}

	static Object* ParentOf(const Object& Entry) { return Entry.Parent; }
	static bool IsDestroying(const Object& Entry) { return Entry.Destroying; }
	bool HasChildren(const Object& Entry) const
	{
		return std::any_of(Objects.begin(), Objects.end(), [&](const auto& Pair) { return Pair.second.Parent == &Entry; });
	}

	bool Attach(Object& Parent, Object& Child)
	{
		Trace += 'A';
		if (RefuseAttach)
		{
			return false;
		}
		Child.Parent = &Parent;
		return true;
	}

	bool DetachForRemoval(Object& Parent, Object& Child)
	{
		Trace += 'D';
		if (RefuseDetach || Child.Parent != &Parent)
		{
			return false;
		}
		Child.Parent = nullptr;
		return true;
	}

	void ScheduleRemoval(Object& Entry)
	{
		Trace += 'R';
		Entry.Destroying = true;
	}

	void FlushRemovals()
	{
		std::erase_if(Objects, [](const auto& Pair) { return Pair.second.Destroying; });
	}

	std::map<u16, Object> Objects;
	std::string Trace;
	bool RefuseAttach = false;
	bool RefuseDetach = false;
};

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

bool CheckSpawn()
{
	Store Level;
	Record Parent{1};
	Record Child{2};
	Record Other{3};
	Record Failed{4, false};
	bool Passed = Expect("missing parents and phantom or invalid IDs are rejected before creating a live object",
		!Spawn(Level, Child, 2, 1, false) && !Spawn(Level, Parent, 1, InvalidId, true) &&
		!Spawn(Level, Other, InvalidId, InvalidId, false) && Level.Trace.empty());
	Passed &= Expect("a root and its child spawn once and the child attaches to the existing parent",
		Spawn(Level, Parent, 1, InvalidId, false) && Spawn(Level, Child, 2, 1, false) &&
		Level.Find(2) && Level.Find(2)->Parent == Level.Find(1) &&
		!Spawn(Level, Child, 2, InvalidId, false) && Level.Trace == "SSA");
	Passed &= Expect("construction failure leaves the ID available and does not attempt attachment",
		!Spawn(Level, Failed, 4, 1, false) && !Level.Find(4) && Level.Trace == "SSAS");
	Level.RefuseAttach = true;
	Passed &= Expect("rejected attachment schedules the newly spawned child for cleanup without removing the parent",
		!Spawn(Level, Other, 3, 1, false) && Level.Find(3) && Level.Find(3)->Destroying &&
		!Attach(Level, 3, 1) && !Spawn(Level, Other, 3, InvalidId, false) &&
		Level.Find(1) && !Level.Find(1)->Destroying && Level.Trace == "SSASSAR");
	Level.FlushRemovals();
	Passed &= Expect("the rejected spawn can be retried after cleanup", !Level.Find(3) && Spawn(Level, Other, 3, InvalidId, false));
	return Passed;
}

bool CheckAttachAndRemove()
{
	Store Level;
	Level.Objects.try_emplace(1);
	Level.Objects.try_emplace(2);
	Level.Objects.try_emplace(3);

	bool Passed = Expect("attach updates the parent; duplicate attachment has no additional effect",
		Attach(Level, 2, 1) && Attach(Level, 2, 1) && Attach(Level, 3, 2) && Level.Trace == "AA");
	Passed &= Expect("reject missing objects, implicit reparenting, and direct or indirect cycles",
		!Attach(Level, 2, 8) && !Attach(Level, 8, 2) && !Attach(Level, 3, 1) &&
		!Attach(Level, 1, 1) && !Attach(Level, 1, 3) && Level.Trace == "AA");
	Passed &= Expect("removing a parent requires removing its children first", !Remove(Level, 1) && !Remove(Level, 2) &&
		Level.Trace == "AA");
	Level.RefuseDetach = true;
	Passed &= Expect("failed detach preserves the child for retry",
		!Remove(Level, 3) && Level.Find(3)->Parent == Level.Find(2) &&
		!Level.Find(3)->Destroying && Level.Trace == "AAD");
	Level.RefuseDetach = false;
	Passed &= Expect("detach precedes destroy and a duplicate removal does not deliver either operation again",
		Remove(Level, 3) && Remove(Level, 3) && !Level.Find(3)->Parent &&
		Level.Find(3)->Destroying && Level.Trace == "AADDR");
	Record NewChild{4};
	Passed &= Expect("a retiring object cannot accept new children", !Attach(Level, 1, 3) &&
		!Spawn(Level, NewChild, 4, 3, false) && !Level.Find(4));
	Passed &= Expect("remove the rest from the leaves to the root", Remove(Level, 2) && Remove(Level, 1) &&
		Level.Trace == "AADDRDRR" && !Remove(Level, 9));
	Level.FlushRemovals();
	Passed &= Expect("all objects are removed after the destruction queue drains", Level.Objects.empty());
	return Passed;
}
}

bool Run()
{
	const bool SpawnPassed = CheckSpawn();
	if (CheckAttachAndRemove() && SpawnPassed)
	{
		std::puts("Live object lifecycle checks passed");
		return true;
	}
	return false;
}
}

