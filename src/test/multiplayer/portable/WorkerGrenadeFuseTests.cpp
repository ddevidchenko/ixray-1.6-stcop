#include "../../../xrGame/Multiplayer/WorkerGrenadeFuse.h"

#include <cstdio>
#include <limits>
#include <vector>

namespace WorkerGrenadeFuseTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;
using enum GrenadeContactOutcome;

constexpr GrenadeContactRules Kick{.ExplodeOnKick = true};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool Start(AuthoritativeMap& Map)
{
	return Map.Initialize([] { return true; });
}

// Frames shorter than a tick leave some updates without a due tick. Longer frames catch up.
template <class OnPhase>
bool Drive(AuthoritativeMap& Map, std::chrono::milliseconds Frame, u64 UntilTick, OnPhase Callback)
{
	while (Map.CompletedFixedTick() < UntilTick)
	{
		const auto Update = Map.TickFixedPhases(Frame, [&](TickPhaseContext Phase) {
			Callback(Phase);
			return true;
		}, [](u64) {});
		if (!Update)
		{
			return false;
		}
	}
	return true;
}

bool CheckContactRules()
{
	bool Passed = Expect("a grenade without contact rules ignores every contact",
		ResolveGrenadeContact({}, 0, 0.f) == Ignore && ResolveGrenadeContact({}, 100000, 50.f) == Ignore);

	constexpr GrenadeContactRules Safe{.SafeTime = 500};
	Passed &= Expect("a contact inside the safe window disarms the fuse up to the last millisecond",
		ResolveGrenadeContact(Safe, 0, 10.f) == Disarm && ResolveGrenadeContact(Safe, 499, 10.f) == Disarm &&
		ResolveGrenadeContact(Safe, 500, 10.f) == Ignore);

	constexpr GrenadeContactRules Delayed{.DelayTime = 300, .ExplodeOnKick = true};
	Passed &= Expect("a contact inside the delay window is skipped and a later kick detonates",
		ResolveGrenadeContact(Delayed, 299, 10.f) == Ignore && ResolveGrenadeContact(Delayed, 300, 10.f) == Detonate);

	constexpr GrenadeContactRules Layered{.SafeTime = 200, .DelayTime = 400, .ExplodeOnKick = true};
	Passed &= Expect("the safe window applies before the delay window",
		ResolveGrenadeContact(Layered, 100, 10.f) == Disarm && ResolveGrenadeContact(Layered, 250, 10.f) == Ignore &&
		ResolveGrenadeContact(Layered, 400, 10.f) == Detonate);

	constexpr GrenadeContactRules Slow{.ExplodeOnKick = true, .MinExplosionSpeed = 5.f};
	constexpr GrenadeContactRules SlowDud{.ExplodeOnKick = true, .MinExplosionSpeed = 5.f, .DeactivateOnLowSpeed = true};
	Passed &= Expect("a slow kick keeps the fuse running unless the rules deactivate it",
		ResolveGrenadeContact(Slow, 1000, 4.9f) == Ignore && ResolveGrenadeContact(SlowDud, 1000, 4.9f) == Disarm);
	Passed &= Expect("a kick at the minimum speed detonates",
		ResolveGrenadeContact(Slow, 1000, 5.f) == Detonate && ResolveGrenadeContact(SlowDud, 1000, 5.f) == Detonate);

	constexpr GrenadeContactRules AnySpeed{.ExplodeOnKick = true, .DeactivateOnLowSpeed = true};
	Passed &= Expect("without a minimum speed every kick detonates",
		ResolveGrenadeContact(Kick, 0, 0.f) == Detonate && ResolveGrenadeContact(AnySpeed, 0, 0.f) == Detonate);
	return Passed;
}

bool CheckTimedFuse()
{
	struct Observations
	{
		std::vector<u64> Detonations;
		bool operator==(const Observations&) const = default;
	};

	bool Valid = true;
	const auto Sample = [&](std::chrono::milliseconds Frame) {
		AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
		Valid &= Start(Map);
		WorkerGrenadeFuse Fuse;
		Observations Result;
		Valid &= Drive(Map, Frame, 200, [&](TickPhaseContext Phase) {
			if (Phase.Tick == 1 && Phase.Phase == TickPhase::Weapons)
			{
				Valid &= Fuse.Arm(Map, 3500);
			}
			if (Phase.Phase != TickPhase::ResolveAndCommit)
			{
				Valid &= !Fuse.Resolve(Map);
				return;
			}
			if (Fuse.Resolve(Map))
			{
				Result.Detonations.push_back(Phase.Tick);
				Valid &= !Fuse.Resolve(Map);
			}
		});
		return Result;
	};

	const Observations Expected{{176}};
	const auto Regular = Sample(20ms);
	const auto CatchUp = Sample(80ms);
	const auto Sparse = Sample(10ms);
	return Expect("a timed fuse detonates once at its tick age through catch-up and frames without a due tick",
		Valid && Regular == Expected && CatchUp == Expected && Sparse == Expected);
}

bool CheckArmingInstant()
{
	const auto DetonationTick = [](u32 Duration, bool BetweenTicks) -> u64 {
		AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
		WorkerGrenadeFuse Fuse;
		u64 Detonated = 0;
		const auto Resolve = [&](TickPhaseContext Phase) {
			if (Phase.Tick == 5 && Phase.Phase == TickPhase::Decisions && !BetweenTicks && !Fuse.Arm(Map, Duration))
			{
				Detonated = u64(-1);
			}
			if (Phase.Phase == TickPhase::ResolveAndCommit && Fuse.Resolve(Map))
			{
				Detonated = Phase.Tick;
			}
		};
		if (!Start(Map) || !Drive(Map, 20ms, 5, Resolve) || (BetweenTicks && !Fuse.Arm(Map, Duration)) ||
			!Drive(Map, 20ms, 20, Resolve))
		{
			return u64(-1);
		}
		return Detonated;
	};

	bool Passed = Expect("a fuse armed between ticks counts from the last completed tick",
		DetonationTick(30, false) == 7 && DetonationTick(30, true) == 7);
	Passed &= Expect("a partial tick of fuse time rounds up to the next tick",
		DetonationTick(21, false) == 7 && DetonationTick(20, false) == 6);
	Passed &= Expect("a zero fuse detonates in the arming tick or, between ticks, in the next one",
		DetonationTick(0, false) == 5 && DetonationTick(0, true) == 6);
	return Passed;
}

bool CheckFuseReadings()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	WorkerGrenadeFuse Fuse;
	bool Passed = Start(Map) && Expect("an unarmed fuse has no age or remaining time",
		!Fuse.IsArmed() && !Fuse.SinceArming(Map) && !Fuse.Remaining(Map) && !Fuse.HasDetonated());

	Passed &= Drive(Map, 20ms, 3, [&](TickPhaseContext Phase) {
		if (Phase.Tick == 2 && Phase.Phase == TickPhase::Weapons)
		{
			Passed &= Fuse.Arm(Map, 100) && Fuse.IsArmed();
			Passed &= Expect("arming starts with the full duration", Fuse.SinceArming(Map) == 0 && Fuse.Remaining(Map) == 100u);
		}
		if (Phase.Tick == 3 && Phase.Phase == TickPhase::Decisions)
		{
			Passed &= Expect("a fuse ages one tick per tick", Fuse.SinceArming(Map) == 20 && Fuse.Remaining(Map) == 80u);
		}
	});
	Passed &= Expect("between ticks a fuse reads the last completed tick",
		Fuse.SinceArming(Map) == 20 && Fuse.Remaining(Map) == 80u);

	Passed &= Drive(Map, 20ms, 9, [&](TickPhaseContext Phase) {
		if (Phase.Tick == 7 && Phase.Phase == TickPhase::ResolveAndCommit)
		{
			Passed &= Expect("the remaining time reaches zero on the detonation tick",
				Fuse.SinceArming(Map) == 100 && Fuse.Remaining(Map) == 0u);
			Passed &= Expect("the fuse detonates on that tick", Fuse.Resolve(Map));
		}
		else if (Phase.Phase == TickPhase::ResolveAndCommit)
		{
			Passed &= !Fuse.Resolve(Map);
		}
	});
	return Passed && Expect("a detonated fuse is spent and has no readings",
		Fuse.HasDetonated() && !Fuse.IsArmed() && !Fuse.SinceArming(Map) && !Fuse.Remaining(Map));
}

bool CheckContactTiming()
{
	bool Passed = true;
	const auto Run = [&](GrenadeContactRules Rules, u32 Duration, u64 ContactTick, GrenadeContactOutcome Expected,
						 std::vector<u64>& Detonations) {
		AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
		WorkerGrenadeFuse Fuse;
		Passed &= Start(Map) && Drive(Map, 80ms, 60, [&](TickPhaseContext Phase) {
			if (Phase.Tick == 1 && Phase.Phase == TickPhase::Weapons)
			{
				Passed &= Expect("contact before arming is ignored", Fuse.RecordContact(Map, Rules, 10.f) == Ignore);
				Passed &= Fuse.Arm(Map, Duration);
			}
			if (Phase.Tick == ContactTick && Phase.Phase == TickPhase::Prepare)
			{
				Passed &= Expect("contact outside the solver is ignored", Fuse.RecordContact(Map, Rules, 10.f) == Ignore);
			}
			if (Phase.Tick == ContactTick && Phase.Phase == TickPhase::Physics && Phase.PhysicsSubstep == 2)
			{
				Passed &= Fuse.IsArmed() &&
					Expect("the solver reports the authored contact outcome", Fuse.RecordContact(Map, Rules, 10.f) == Expected);
			}
			if (Phase.Tick == ContactTick && Phase.Phase == TickPhase::Physics && Phase.PhysicsSubstep == 3)
			{
				// A disarmed fuse ignores contact, and a skipped contact is skipped again at the same tick age.
				Passed &= Expect("a later substep cannot change the contact outcome",
					Fuse.RecordContact(Map, Rules, 10.f) == Ignore);
			}
			if (Phase.Tick == ContactTick && Phase.Phase == TickPhase::PoseHistory)
			{
				Passed &= Expect("a disarming or detonating contact disarms the fuse",
					Fuse.IsArmed() == (Expected == Ignore));
			}
			if (Phase.Phase == TickPhase::ResolveAndCommit && Fuse.Resolve(Map))
			{
				Detonations.push_back(Phase.Tick);
			}
		});
	};

	// Each contact arrives 40 ms after arming.
	std::vector<u64> Kicked;
	Run(Kick, 3000, 3, Detonate, Kicked);
	Passed &= Expect("a kick detonates once in the same tick", Kicked == std::vector<u64>{3});

	std::vector<u64> Dud;
	Run({.SafeTime = 100, .ExplodeOnKick = true}, 3000, 3, Disarm, Dud);
	Passed &= Expect("a contact in the safe window leaves a dud", Dud.empty());

	std::vector<u64> Delayed;
	Run({.DelayTime = 100, .ExplodeOnKick = true}, 60, 3, Ignore, Delayed);
	Passed &= Expect("a skipped contact leaves the timer running", Delayed == std::vector<u64>{4});

	std::vector<u64> Simultaneous;
	Run(Kick, 40, 3, Detonate, Simultaneous);
	Passed &= Expect("a kick and a due timer in one tick detonate once", Simultaneous == std::vector<u64>{3});
	return Passed;
}

bool CheckRequestedDetonation()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	WorkerGrenadeFuse Armed;
	WorkerGrenadeFuse Lying;
	WorkerGrenadeFuse BetweenTicks;
	std::vector<u64> ArmedDetonations;
	std::vector<u64> LyingDetonations;
	std::vector<u64> LateDetonations;
	bool Passed = Start(Map);
	const auto Resolve = [&](TickPhaseContext Phase) {
		if (Phase.Tick == 1 && Phase.Phase == TickPhase::Weapons)
		{
			Passed &= Armed.Arm(Map, 3000);
		}
		if (Phase.Phase != TickPhase::ResolveAndCommit)
		{
			return;
		}
		if (Armed.Resolve(Map))
		{
			ArmedDetonations.push_back(Phase.Tick);
		}
		if (Lying.Resolve(Map))
		{
			LyingDetonations.push_back(Phase.Tick);
		}
		if (BetweenTicks.Resolve(Map))
		{
			LateDetonations.push_back(Phase.Tick);
		}
		// A hit applied by the combat batch after the grenade pass.
		if (Phase.Tick == 4)
		{
			Armed.RequestDetonation();
			Armed.Disarm();
			Lying.RequestDetonation();
		}
		if (Phase.Tick == 6)
		{
			Armed.RequestDetonation();
			Lying.RequestDetonation();
		}
	};
	Passed &= Drive(Map, 20ms, 6, Resolve);
	BetweenTicks.RequestDetonation();
	Passed &= Expect("arming keeps a pending detonation", BetweenTicks.Arm(Map, 3000));
	Passed &= Drive(Map, 20ms, 10, Resolve);

	Passed &= Expect("a hit after the grenade pass detonates on the next tick even when disarmed",
		ArmedDetonations == std::vector<u64>{5});
	Passed &= Expect("an unarmed grenade detonates once when hit", LyingDetonations == std::vector<u64>{5});
	Passed &= Expect("a request between ticks detonates on the next tick", LateDetonations == std::vector<u64>{7});
	return Passed && Expect("a detonated fuse stays spent", Armed.HasDetonated() && Lying.HasDetonated() &&
		!Armed.Arm(Map, 1000));
}

bool CheckArmingRules()
{
	AuthoritativeMap Manual(AuthoritativeMap::TickMode::Manual);
	AuthoritativeMap Unstarted(AuthoritativeMap::TickMode::FixedStep);
	WorkerGrenadeFuse Refused;
	bool Passed = Start(Manual) && Expect("only a running fixed-step map can arm a fuse",
		!Refused.Arm(Manual, 1000) && !Refused.Arm(Unstarted, 1000) && !Refused.IsArmed());

	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	WorkerGrenadeFuse Rearmed;
	WorkerGrenadeFuse Cancelled;
	std::vector<u64> RearmedDetonations;
	Passed &= Start(Map) && Drive(Map, 20ms, 40, [&](TickPhaseContext Phase) {
		if (Phase.Phase == TickPhase::Weapons && Phase.Tick == 1)
		{
			Passed &= Rearmed.Arm(Map, 100) && Cancelled.Arm(Map, 100);
		}
		if (Phase.Phase == TickPhase::Weapons && Phase.Tick == 4)
		{
			Passed &= Rearmed.Arm(Map, 100);
			Cancelled.Disarm();
			Passed &= Expect("re-arming restarts the fuse and disarming clears it",
				Rearmed.Remaining(Map) == 100u && !Cancelled.IsArmed() && !Cancelled.Remaining(Map));
		}
		if (Phase.Phase == TickPhase::ResolveAndCommit)
		{
			if (Rearmed.Resolve(Map))
			{
				RearmedDetonations.push_back(Phase.Tick);
			}
			Passed &= Expect("a disarmed fuse never detonates", !Cancelled.Resolve(Map));
		}
	});
	return Passed && Expect("a re-armed fuse detonates once from its latest arming", RearmedDetonations == std::vector<u64>{9});
}
}

bool Run()
{
	bool Passed = CheckContactRules();
	Passed &= CheckTimedFuse();
	Passed &= CheckArmingInstant();
	Passed &= CheckFuseReadings();
	Passed &= CheckContactTiming();
	Passed &= CheckRequestedDetonation();
	Passed &= CheckArmingRules();
	return Passed;
}
}
