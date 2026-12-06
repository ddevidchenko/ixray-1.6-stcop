#include "../../../xrGame/Multiplayer/AntiAim.h"

#include <cmath>
#include <cstdio>
#include <numbers>

namespace AntiAimTests
{
namespace
{
using namespace Multiplayer;

// The shipped burer: half a radian of aim, full detection in one second of steady aim, a tenth lost per second.
constexpr AntiAimDetectionParams Params{0.5f, 1.f, 0.1f};
constexpr float Pi = std::numbers::pi_v<float>;
constexpr u16 Survivor = 7;
constexpr u16 Other = 9;

bool Near(float Actual, float Expected)
{
	return std::fabs(Actual - Expected) < 1e-4f;
}

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

// The native gain of one update, averaging the aim of this update and the previous one.
float Gain(float Angle, float PreviousAngle, float Seconds, bool CanDetect = true)
{
	const float Average = std::fmin(Params.MaxAngle, (Angle + PreviousAngle) / 2.f);
	const float Relative = (Params.MaxAngle - Average) / Params.MaxAngle;
	const float Speed = CanDetect ? Relative * Relative * Params.GainSpeed : 0.f;
	return (Speed - Params.LooseSpeed) * Seconds;
}

bool CheckSteadyAim()
{
	AntiAimDetection Detection;
	bool Correct = Detection.Level() == 0.f && !Detection.Watched();
	// The first update of a target only records its aim.
	Detection.Advance(1000, Survivor, 0.f, true, Params);
	Correct &= Detection.Level() == 0.f && Detection.Watched() == Survivor;
	Detection.Advance(1500, Survivor, 0.f, true, Params);
	Correct &= Near(Detection.Level(), Gain(0.f, 0.f, 0.5f));
	// The level stays within one.
	Detection.Advance(4000, Survivor, 0.f, true, Params);
	Correct &= Detection.Level() == 1.f;
	return Expect("steady aim at the monster raises detection by the native gain up to one", Correct);
}

bool CheckAimAndReach()
{
	AntiAimDetection Detection;
	Detection.Advance(0, Survivor, 0.1f, true, Params);
	Detection.Advance(500, Survivor, 0.3f, true, Params);
	const float Expected = Gain(0.3f, 0.1f, 0.5f);
	bool Correct = Near(Detection.Level(), Expected);

	// Aim beyond the maximum angle, or a target out of reach, only loses detection.
	Detection.Advance(1000, Survivor, Pi, true, Params);
	const float AfterMiss = Expected + Gain(Pi, 0.3f, 0.5f);
	Correct &= Near(Detection.Level(), AfterMiss);
	Detection.Advance(1500, Survivor, 0.f, false, Params);
	Correct &= Near(Detection.Level(), AfterMiss + Gain(0.f, Pi, 0.5f, false)) && Detection.Level() >= 0.f;
	Detection.Advance(9000, Survivor, 0.f, false, Params);
	Correct &= Detection.Level() == 0.f;
	return Expect("aim is averaged over two updates, and missed aim or reach loses detection down to zero", Correct);
}

bool CheckTargetChange()
{
	AntiAimDetection Detection;
	Detection.Advance(0, Survivor, 0.f, true, Params);
	Detection.Advance(500, Survivor, 0.f, true, Params);
	bool Correct = Detection.Level() > 0.f && Detection.LevelOf(Survivor) == Detection.Level();
	// The level belongs to the watched target, so an attack cannot start at another one before its update.
	Correct &= Detection.LevelOf(Other) == 0.f;
	// Another target starts unseen and only records its aim on its first update.
	Detection.Advance(1000, Other, 0.f, true, Params);
	Correct &= Detection.Watched() == Other && Detection.Level() == 0.f && Detection.LevelOf(Survivor) == 0.f;
	Detection.Advance(1500, Other, 0.f, true, Params);
	Correct &= Near(Detection.Level(), Gain(0.f, 0.f, 0.5f));
	return Expect("the level belongs to the watched target, and a new target starts unseen", Correct);
}

bool CheckRestartAndForget()
{
	AntiAimDetection Detection;
	Detection.Advance(0, Survivor, 0.f, true, Params);
	Detection.Advance(4000, Survivor, 0.f, true, Params);
	// An attack restarts detection: the next update measures from the restart against a missed previous aim.
	Detection.Restart(5000);
	bool Correct = Detection.Level() == 0.f && Detection.Watched() == Survivor;
	Detection.Advance(5500, Survivor, 0.f, true, Params);
	Correct &= Near(Detection.Level(), std::fmax(0.f, Gain(0.f, Pi, 0.5f)));
	Detection.Advance(6000, Survivor, 0.f, true, Params);
	Correct &= Near(Detection.Level(), std::fmax(0.f, Gain(0.f, Pi, 0.5f)) + Gain(0.f, 0.f, 0.5f));

	// The target leaving the level forgets it, so a later object with its ID starts unseen.
	Detection.Forget(Other);
	Correct &= Detection.Watched() == Survivor && Detection.Level() > 0.f;
	Detection.Forget(Survivor);
	Correct &= !Detection.Watched() && Detection.Level() == 0.f;
	Detection.Advance(7000, Survivor, 0.f, true, Params);
	Correct &= Detection.Level() == 0.f;

	// A new life forgets everything.
	Detection.Advance(7500, Survivor, 0.f, true, Params);
	Detection.Reset();
	Correct &= !Detection.Watched() && Detection.Level() == 0.f;
	return Expect("an attack restarts detection, and a released target or a new life forgets it", Correct);
}

bool CheckEarlierClock()
{
	AntiAimDetection Detection;
	Detection.Advance(1000, Survivor, 0.f, true, Params);
	Detection.Advance(1500, Survivor, 0.f, true, Params);
	const float Level = Detection.Level();
	// An earlier or repeated reading measures no time.
	Detection.Advance(100, Survivor, 0.f, true, Params);
	Detection.Advance(100, Survivor, 0.f, true, Params);
	bool Correct = Near(Detection.Level(), Level);
	Detection.Advance(600, Survivor, 0.f, true, Params);
	Correct &= Near(Detection.Level(), Level + Gain(0.f, 0.f, 0.5f));
	return Expect("an earlier or repeated clock reading measures no time", Correct);
}

bool CheckTickPartitions()
{
	// Steady aim reaches the same level whether a second passes in 20 ms ticks or in uneven frames.
	AntiAimDetection Ticks;
	AntiAimDetection Frames;
	Ticks.Advance(0, Survivor, 0.2f, true, Params);
	Frames.Advance(0, Survivor, 0.2f, true, Params);
	for (u32 Now = 20; Now <= 600; Now += 20)
	{
		Ticks.Advance(Now, Survivor, 0.2f, true, Params);
	}
	for (const u32 Now : {7u, 100u, 333u, 334u, 600u})
	{
		Frames.Advance(Now, Survivor, 0.2f, true, Params);
	}
	return Expect("steady aim gives the same level for any partition of time", Near(Ticks.Level(), Frames.Level()) && Near(Ticks.Level(), Gain(0.2f, 0.2f, 0.6f)));
}

constexpr WeaponSnatchParams Snatch{0.1f, 2.f};

WeaponSnatchTarget Holding(float Stamina)
{
	WeaponSnatchTarget Target;
	Target.HoldsWeapon = true;
	Target.WeaponWeight = 4.f;
	Target.Stamina = Stamina;
	Target.LocalActor = true;
	return Target;
}

bool CheckSnatch()
{
	// The loss is the weapon weight times the factor, and a tired local player drops the weapon.
	bool Correct = ResolveWeaponSnatch(Snatch, Holding(1.f)) == WeaponSnatch{0.4f, false};
	Correct &= ResolveWeaponSnatch(Snatch, Holding(0.8f)) == WeaponSnatch{0.4f, false};
	Correct &= ResolveWeaponSnatch(Snatch, Holding(0.79f)) == WeaponSnatch{0.4f, true};

	// An item in a persistent slot stays in hand.
	WeaponSnatchTarget Persistent = Holding(0.1f);
	Persistent.PersistentSlot = true;
	Correct &= ResolveWeaponSnatch(Snatch, Persistent) == WeaponSnatch{0.4f, false};

	// Without a weapon nothing happens.
	WeaponSnatchTarget Empty = Holding(0.1f);
	Empty.HoldsWeapon = false;
	Correct &= ResolveWeaponSnatch(Snatch, Empty) == WeaponSnatch{};
	return Expect("a snatch costs stamina by weapon weight and a tired local player drops a weapon outside persistent slots", Correct);
}

bool CheckSnatchOwners()
{
	// A survivor on a worker and another player pay stamina but keep the weapon.
	WeaponSnatchTarget Survivor = Holding(0.1f);
	Survivor.LocalActor = false;
	Survivor.Worker = true;
	bool Correct = ResolveWeaponSnatch(Snatch, Survivor) == WeaponSnatch{0.4f, false};
	WeaponSnatchTarget Remote = Holding(0.1f);
	Remote.LocalActor = false;
	Correct &= ResolveWeaponSnatch(Snatch, Remote) == WeaponSnatch{0.4f, false};

	// God mode protects only the local player on an ordinary level.
	WeaponSnatchTarget Protected = Holding(0.1f);
	Protected.GodMode = true;
	Correct &= ResolveWeaponSnatch(Snatch, Protected) == WeaponSnatch{};
	Survivor.GodMode = true;
	Correct &= ResolveWeaponSnatch(Snatch, Survivor) == WeaponSnatch{0.4f, false};
	return Expect("only the local player on an ordinary level drops the weapon or is protected by god mode", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckSteadyAim();
	Passed &= CheckAimAndReach();
	Passed &= CheckTargetChange();
	Passed &= CheckRestartAndForget();
	Passed &= CheckEarlierClock();
	Passed &= CheckTickPartitions();
	Passed &= CheckSnatch();
	Passed &= CheckSnatchOwners();
	if (Passed)
	{
		std::puts("Anti-aim checks passed");
	}
	return Passed;
}
} // namespace AntiAimTests
