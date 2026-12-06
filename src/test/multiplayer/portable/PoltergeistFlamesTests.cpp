#include "../../../xrGame/Multiplayer/PoltergeistFlames.h"

#include <cstdio>
#include <utility>
#include <vector>

namespace PoltergeistFlamesTests
{
namespace
{
using namespace Multiplayer;

// The shipped flamer: 1 s preparation, 6 s of fire, a hit at most every 200 ms, three flames and 2 s between starts.
constexpr PoltergeistFlameParams Shipped{1000, 6000, 200, 3, 2000};
constexpr u16 Survivor = 7;
constexpr u16 Stalker = 9;

enum class Kind
{
	Fire,
	Hit,
	Stop,
	Release,
};

struct Event
{
	Kind What;
	int Flame;
	u32 Now;
	u16 Target = 0;

	bool operator==(const Event&) const = default;
};

// Advances the flames and records what the native owner is asked to do. Hits land unless Missing is set.
struct Recorder
{
	std::vector<Event> Events;
	bool Missing = false;

	void Advance(PoltergeistFlames<int>& Flames, u32 Now, const PoltergeistFlameParams& Params = Shipped)
	{
		Flames.Advance(
			Now, Params, [&](int& Flame) { Events.push_back({Kind::Fire, Flame, Now}); },
			[&](int& Flame, u16 Target)
			{
				Events.push_back({Kind::Hit, Flame, Now, Target});
				return !Missing;
			},
			[&](int& Flame) { Events.push_back({Kind::Stop, Flame, Now}); });
	}

	[[nodiscard]] std::vector<Event> Take()
	{
		return std::exchange(Events, {});
	}
};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckStartGate()
{
	PoltergeistFlames<int> Flames;
	// The first flame does not wait for the delay, even early on the worker clock.
	bool Correct = Flames.CanStart(0, Shipped) && Flames.Size() == 0;
	Flames.Start(1000, Survivor, 1);
	// The next start waits strictly longer than the delay after the previous one.
	Correct &= Flames.Size() == 1 && !Flames.CanStart(3000, Shipped) && Flames.CanStart(3001, Shipped);
	Flames.Start(3001, Survivor, 2);
	Flames.Start(5002, Stalker, 3);
	// Three flames burn at once, however long ago the last one started.
	Correct &= Flames.Size() == 3 && !Flames.CanStart(60000, Shipped);
	return Expect("a flame starts when fewer than the count burn and strictly after the delay since the last start", Correct);
}

bool CheckPrepareAndFire()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Flames.Start(1000, Survivor, 1);
	Owner.Advance(Flames, 1000);
	Owner.Advance(Flames, 2000);
	bool Correct = Owner.Take().empty();
	// The flame fires strictly after its preparation and may hit its target in the same update.
	Owner.Advance(Flames, 2001);
	Correct &= Owner.Take() == std::vector<Event>{{Kind::Fire, 1, 2001}, {Kind::Hit, 1, 2001, Survivor}};
	// A flame fires once.
	Owner.Advance(Flames, 2002);
	Correct &= Owner.Take().empty();
	return Expect("a flame prepares for its delay, then fires once and can hit in the same update", Correct);
}

bool CheckFireStartsAtUpdate()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Owner.Missing = true;
	Flames.Start(0, Survivor, 1);
	// A late update starts the fire at its own time, as the native state machine does.
	Owner.Advance(Flames, 1500);
	bool Correct = Owner.Take() == std::vector<Event>{{Kind::Fire, 1, 1500}, {Kind::Hit, 1, 1500, Survivor}};
	Owner.Advance(Flames, 7500);
	Correct &= Owner.Take() == std::vector<Event>{{Kind::Hit, 1, 7500, Survivor}};
	Owner.Advance(Flames, 7501);
	Correct &= Owner.Take() == std::vector<Event>{{Kind::Stop, 1, 7501}} && Flames.Size() == 0;
	return Expect("the fire lasts from the update that starts it", Correct);
}

bool CheckHitCadence()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Owner.Missing = true;
	Flames.Start(0, Survivor, 1);
	Owner.Advance(Flames, 1001);
	// A ray that misses the target is cast again on the next update.
	Owner.Advance(Flames, 1002);
	bool Correct = Owner.Take() == std::vector<Event>{{Kind::Fire, 1, 1001}, {Kind::Hit, 1, 1001, Survivor}, {Kind::Hit, 1, 1002, Survivor}};

	// A landed hit waits strictly longer than the hit delay.
	Owner.Missing = false;
	Owner.Advance(Flames, 1003);
	Owner.Advance(Flames, 1203);
	Owner.Advance(Flames, 1204);
	Correct &= Owner.Take() == std::vector<Event>{{Kind::Hit, 1, 1003, Survivor}, {Kind::Hit, 1, 1204, Survivor}};
	return Expect("a missed ray retries on the next update and a landed hit waits for the hit delay", Correct);
}

bool CheckBurnOut()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Flames.Start(0, Survivor, 1);
	Owner.Advance(Flames, 1001);
	(void)Owner.Take();
	Owner.Advance(Flames, 7001);
	bool Correct = Owner.Take() == std::vector<Event>{{Kind::Hit, 1, 7001, Survivor}} && Flames.Size() == 1;
	// The flame stops strictly after its fire time, without a last hit, and leaves the count.
	Owner.Advance(Flames, 7002);
	Correct &= Owner.Take() == std::vector<Event>{{Kind::Stop, 1, 7002}} && Flames.Size() == 0;
	Owner.Advance(Flames, 9000);
	Correct &= Owner.Take().empty();

	// A flame that burns out in an update frees its place for a start after that update.
	PoltergeistFlameParams Single = Shipped;
	Single.Count = 1;
	PoltergeistFlames<int> One;
	One.Start(0, Survivor, 1);
	Owner.Advance(One, 1001, Single);
	Correct &= !One.CanStart(7002, Single);
	Owner.Advance(One, 7002, Single);
	Correct &= One.CanStart(7002, Single);
	return Expect("a flame stops after its fire time without hitting and frees its place", Correct);
}

bool CheckSeparateFlames()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Flames.Start(0, Survivor, 1);
	Flames.Start(500, Stalker, 2);
	Owner.Advance(Flames, 1001);
	Owner.Advance(Flames, 1501);
	const bool Correct = Owner.Take() == std::vector<Event>{
		{Kind::Fire, 1, 1001},
		{Kind::Hit, 1, 1001, Survivor},
		{Kind::Hit, 1, 1501, Survivor},
		{Kind::Fire, 2, 1501},
		{Kind::Hit, 2, 1501, Stalker},
	};
	return Expect("each flame keeps its own target, preparation and hit timing", Correct);
}

bool CheckForgottenTarget()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Flames.Start(0, Survivor, 1);
	Flames.Start(0, Stalker, 2);
	Owner.Advance(Flames, 1001);
	(void)Owner.Take();

	// A destroyed target cannot be hit, so a later object with its ID is safe from the old flame.
	Flames.Forget(Survivor);
	Flames.Forget(42);
	Owner.Advance(Flames, 1300);
	bool Correct = Owner.Take() == std::vector<Event>{{Kind::Hit, 2, 1300, Stalker}};
	// The flame still burns for its fire time.
	Owner.Advance(Flames, 7002);
	Correct &= Owner.Take() == std::vector<Event>{{Kind::Stop, 1, 7002}, {Kind::Stop, 2, 7002}};

	// A new flame aimed at the new life with that ID hits it.
	Flames.Start(8000, Survivor, 3);
	Owner.Advance(Flames, 9001);
	Correct &= Owner.Take() == std::vector<Event>{{Kind::Fire, 3, 9001}, {Kind::Hit, 3, 9001, Survivor}};
	return Expect("a forgotten target is never hit and its flames still burn out", Correct);
}

bool CheckClear()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Flames.Start(0, Survivor, 1);
	Flames.Start(2001, Stalker, 2);
	Owner.Advance(Flames, 2001);
	(void)Owner.Take();

	std::vector<int> Released;
	Flames.Clear([&](int& Flame) { Released.push_back(Flame); });
	bool Correct = Released == std::vector{1, 2} && Flames.Size() == 0;
	Owner.Advance(Flames, 9000);
	Correct &= Owner.Take().empty();
	// A cleared owner starts again without waiting for the delay.
	Correct &= Flames.CanStart(2002, Shipped);
	return Expect("clearing releases every flame once and forgets the last start", Correct);
}

bool CheckEarlierClock()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	Flames.Start(5000, Survivor, 1);
	// An earlier reading is not a long wait: the flame neither fires nor stops.
	Owner.Advance(Flames, 100);
	bool Correct = Owner.Take().empty() && !Flames.CanStart(100, Shipped);
	Owner.Advance(Flames, 6001);
	(void)Owner.Take();
	Owner.Advance(Flames, 200);
	Correct &= Owner.Take().empty() && Flames.Size() == 1;
	return Expect("an earlier clock reading neither starts, fires, hits nor stops a flame", Correct);
}

bool CheckTickTimeline()
{
	PoltergeistFlames<int> Flames;
	Recorder Owner;
	std::vector<u32> Starts;
	int Next = 1;
	// A worker starts flames in Decisions and advances them in PoseHistory of the same 20 ms tick.
	for (u32 Now = 20; Now <= 9080; Now += 20)
	{
		if (Flames.CanStart(Now, Shipped))
		{
			Flames.Start(Now, Survivor, Next++);
			Starts.push_back(Now);
		}
		Owner.Advance(Flames, Now);
	}

	std::vector<u32> Fires;
	std::vector<u32> Stops;
	u32 FirstHits = 0;
	u32 LastHit = 0;
	for (const Event& Happened : Owner.Events)
	{
		if (Happened.What == Kind::Fire)
		{
			Fires.push_back(Happened.Now);
		}
		if (Happened.What == Kind::Stop)
		{
			Stops.push_back(Happened.Now);
		}
		if (Happened.What == Kind::Hit && Happened.Flame == 1)
		{
			++FirstHits;
			LastHit = Happened.Now;
		}
	}

	// Strict deadlines on 20 ms ticks: fire 1020 ms after the start, hits every 220 ms, a stop 6020 ms after the fire.
	bool Correct = Starts == std::vector<u32>{20, 2040, 4060, 7080};
	Correct &= Fires == std::vector<u32>{1040, 3060, 5080, 8100};
	Correct &= Stops == std::vector<u32>{7060, 9080};
	Correct &= FirstHits == 28 && LastHit == 6980;
	return Expect("on 20 ms ticks three flames start, fire, hit and stop on their strict deadlines", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckStartGate();
	Passed &= CheckPrepareAndFire();
	Passed &= CheckFireStartsAtUpdate();
	Passed &= CheckHitCadence();
	Passed &= CheckBurnOut();
	Passed &= CheckSeparateFlames();
	Passed &= CheckForgottenTarget();
	Passed &= CheckClear();
	Passed &= CheckEarlierClock();
	Passed &= CheckTickTimeline();
	if (Passed)
	{
		std::puts("Poltergeist flame checks passed");
	}
	return Passed;
}
} // namespace PoltergeistFlamesTests
