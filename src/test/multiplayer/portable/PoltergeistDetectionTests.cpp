#include "../../../xrGame/Multiplayer/PoltergeistDetection.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace PoltergeistDetectionTests
{
namespace
{
using namespace Multiplayer;

constexpr PoltergeistDetectionParams Params{20.f, 2.f, 1.f, 1.f, 0.f, 100.f};
constexpr PoltergeistPoint Self{0.f, 0.f, 0.f};
constexpr u16 Survivor = 7;
constexpr u16 Bystander = 9;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool Near(float Actual, float Expected)
{
	return std::fabs(Actual - Expected) < 1e-5f;
}

float Distance(const PoltergeistPoint& From, const PoltergeistPoint& To)
{
	const float X = To[0] - From[0];
	const float Y = To[1] - From[1];
	const float Z = To[2] - From[2];
	return std::sqrt(X * X + Y * Y + Z * Z);
}

// The native gain of one update for a target that moved from Previous to Current.
float Gain(const PoltergeistDetectionParams& With, const PoltergeistPoint& Previous, const PoltergeistPoint& Current, float Seconds, float Immunity = 1.f, const PoltergeistPoint& Watcher = Self)
{
	const float Relative = Distance(Watcher, Current) / With.FarRange;
	const float Range = Relative * With.FarRangeFactor + (1.f - Relative) * With.NearRangeFactor;
	const float Speed = std::pow(1.f + Distance(Previous, Current) / Seconds, With.SpeedFactor) - 1.f;
	return Seconds * 0.03f * Immunity * Range * Speed;
}

PoltergeistSighting Sight(u16 Id, PoltergeistPoint Position, float Immunity = 1.f, bool Ignored = false)
{
	return {Id, Position, Immunity, Ignored};
}

bool CheckMovement()
{
	PoltergeistDetection Detection;
	constexpr PoltergeistPoint Start{10.f, 0.f, 0.f};
	constexpr PoltergeistPoint Moved{8.f, 0.f, 6.f};
	const std::vector First{Sight(Survivor, Start)};
	Detection.Advance(1000, Self, First, Params);
	// The first sighting only records where the target stands.
	bool Correct = Detection.Level(Survivor) == 0.f;

	const std::vector Second{Sight(Survivor, Moved, 0.5f)};
	Detection.Advance(1500, Self, Second, Params);
	const float Expected = Gain(Params, Start, Moved, 0.5f, 0.5f);
	Correct &= Expected > 0.f && Near(Detection.Level(Survivor), Expected);
	// A target that stands still adds nothing.
	Detection.Advance(2000, Self, Second, Params);
	Correct &= Near(Detection.Level(Survivor), Expected);
	return Expect("a moving target raises its level by the native gain, scaled by its psy immunity", Correct);
}

bool CheckWatcherPlace()
{
	PoltergeistDetection Detection;
	constexpr PoltergeistPoint Watcher{100.f, 5.f, -40.f};
	Detection.Advance(0, Watcher, std::vector{Sight(Survivor, {110.f, 5.f, -40.f})}, Params);
	// The range factor follows the distance from the poltergeist, wherever it hovers.
	Detection.Advance(500, Watcher, std::vector{Sight(Survivor, {108.f, 5.f, -34.f})}, Params);
	bool Correct = Near(Detection.Level(Survivor), Gain(Params, {110.f, 5.f, -40.f}, {108.f, 5.f, -34.f}, 0.5f, 1.f, Watcher));
	// A target near the world origin but far from the poltergeist adds nothing.
	Detection.Advance(1000, Watcher, std::vector{Sight(Bystander, {0.f, 0.f, 0.f})}, Params);
	Detection.Advance(1500, Watcher, std::vector{Sight(Bystander, {0.f, 0.f, 3.f})}, Params);
	Correct &= Detection.Level(Bystander) == 0.f;
	return Expect("ranges are measured from the poltergeist", Correct);
}

bool CheckRangeAndIgnore()
{
	PoltergeistDetection Detection;
	Detection.Advance(0, Self, std::vector{Sight(Survivor, {30.f, 0.f, 0.f}), Sight(Bystander, {5.f, 0.f, 0.f}, 1.f, true)}, Params);
	Detection.Advance(500, Self, std::vector{Sight(Survivor, {25.f, 0.f, 0.f}), Sight(Bystander, {3.f, 0.f, 0.f}, 1.f, true)}, Params);
	bool Correct = Detection.Level(Survivor) == 0.f && Detection.Level(Bystander) == 0.f;
	// An ignored target keeps its position fresh, so it is measured from its last place once it counts again.
	Detection.Advance(1000, Self, std::vector{Sight(Bystander, {3.f, 0.f, 1.f})}, Params);
	Correct &= Near(Detection.Level(Bystander), Gain(Params, {3.f, 0.f, 0.f}, {3.f, 0.f, 1.f}, 0.5f));
	return Expect("targets beyond the far range and ignored targets add nothing", Correct);
}

bool CheckTargetsApart()
{
	PoltergeistDetection Detection;
	Detection.Advance(0, Self, std::vector{Sight(Survivor, {4.f, 0.f, 0.f}), Sight(Bystander, {6.f, 0.f, 0.f})}, Params);
	Detection.Advance(500, Self, std::vector{Sight(Survivor, {4.f, 0.f, 2.f}), Sight(Bystander, {6.f, 0.f, 0.f})}, Params);
	const float Moved = Gain(Params, {4.f, 0.f, 0.f}, {4.f, 0.f, 2.f}, 0.5f);
	bool Correct = Near(Detection.Level(Survivor), Moved) && Detection.Level(Bystander) == 0.f;

	// The bystander is not watched for one update, so its old place cannot measure its next movement.
	Detection.Advance(1000, Self, std::vector{Sight(Survivor, {4.f, 0.f, 2.f})}, Params);
	Detection.Advance(1500, Self, std::vector{Sight(Survivor, {4.f, 0.f, 2.f}), Sight(Bystander, {2.f, 0.f, 9.f})}, Params);
	Correct &= Detection.Level(Bystander) == 0.f && Near(Detection.Level(Survivor), Moved);
	Detection.Advance(2000, Self, std::vector{Sight(Bystander, {2.f, 0.f, 8.f})}, Params);
	Correct &= Near(Detection.Level(Bystander), Gain(Params, {2.f, 0.f, 9.f}, {2.f, 0.f, 8.f}, 0.5f));
	return Expect("each target keeps its own level, measured only between consecutive sightings", Correct);
}

bool CheckDecayAndBounds()
{
	constexpr PoltergeistDetectionParams Fading{20.f, 2.f, 1.f, 1.f, 2.f, 3.f};
	PoltergeistDetection Detection;
	Detection.Advance(0, Self, {}, Fading);
	Detection.Alarm(Survivor, Fading.MaxLevel);
	bool Correct = Detection.Level(Survivor) == 3.f;
	// Every level decays at the loose speed, watched or not, and never drops below zero.
	Detection.Advance(500, Self, {}, Fading);
	Correct &= Near(Detection.Level(Survivor), 2.f);
	Detection.Advance(2500, Self, {}, Fading);
	Correct &= Detection.Level(Survivor) == 0.f;

	// Fast movement cannot raise a level past the maximum.
	constexpr PoltergeistDetectionParams Capped{20.f, 2.f, 1.f, 2.f, 0.f, 0.5f};
	Detection.Advance(3000, Self, std::vector{Sight(Bystander, {1.f, 0.f, 0.f})}, Capped);
	Detection.Advance(3100, Self, std::vector{Sight(Bystander, {1.f, 0.f, 19.f})}, Capped);
	Correct &= Gain(Capped, {1.f, 0.f, 0.f}, {1.f, 0.f, 19.f}, 0.1f) > 1.f && Detection.Level(Bystander) == 0.5f;
	return Expect("levels decay at the loose speed and stay between zero and the maximum", Correct);
}

bool CheckTiming()
{
	PoltergeistDetection Detection;
	Detection.Advance(0, Self, std::vector{Sight(Survivor, {4.f, 0.f, 0.f})}, Params);
	// A gap of two seconds or more measures no speed.
	Detection.Advance(2000, Self, std::vector{Sight(Survivor, {4.f, 0.f, 3.f})}, Params);
	bool Correct = Detection.Level(Survivor) == 0.f;
	// A repeated reading changes nothing, including the place the next movement is measured from.
	Detection.Advance(2000, Self, std::vector{Sight(Survivor, {9.f, 0.f, 9.f})}, Params);
	Detection.Advance(2500, Self, std::vector{Sight(Survivor, {4.f, 0.f, 4.f})}, Params);
	const float Expected = Gain(Params, {4.f, 0.f, 3.f}, {4.f, 0.f, 4.f}, 0.5f);
	Correct &= Near(Detection.Level(Survivor), Expected);
	// An earlier reading restarts the clock without measuring or decaying.
	Detection.Advance(100, Self, std::vector{Sight(Survivor, {4.f, 0.f, 9.f})}, Params);
	Correct &= Near(Detection.Level(Survivor), Expected);
	Detection.Advance(600, Self, std::vector{Sight(Survivor, {4.f, 0.f, 8.f})}, Params);
	Correct &= Near(Detection.Level(Survivor), Expected + Gain(Params, {4.f, 0.f, 9.f}, {4.f, 0.f, 8.f}, 0.5f));
	return Expect("only gaps between zero and two seconds measure speed, and an earlier reading restarts the clock", Correct);
}

bool CheckAlarmAndLifetime()
{
	constexpr PoltergeistDetectionParams Fading{20.f, 2.f, 1.f, 1.f, 1.f, 100.f};
	PoltergeistDetection Detection;
	Detection.Advance(0, Self, std::vector{Sight(Survivor, {4.f, 0.f, 0.f})}, Fading);
	// A hit reveals the attacker at once, whether or not it is watched.
	Detection.Alarm(Bystander, Fading.MaxLevel);
	bool Correct = Detection.Level(Bystander) == 100.f && Detection.Level(Survivor) == 0.f;

	// A destroyed object drops its level, so a later object with the same ID starts unseen.
	Detection.Forget(Bystander);
	Correct &= Detection.Level(Bystander) == 0.f;

	// A new life forgets everything.
	Detection.Alarm(Survivor, Fading.MaxLevel);
	Detection.Reset();
	Correct &= Detection.Level(Survivor) == 0.f;
	Detection.Advance(500, Self, std::vector{Sight(Survivor, {4.f, 0.f, 9.f})}, Fading);
	Correct &= Detection.Level(Survivor) == 0.f;
	return Expect("a hit reveals its attacker, and destruction and a new life forget levels", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckMovement();
	Passed &= CheckWatcherPlace();
	Passed &= CheckRangeAndIgnore();
	Passed &= CheckTargetsApart();
	Passed &= CheckDecayAndBounds();
	Passed &= CheckTiming();
	Passed &= CheckAlarmAndLifetime();
	if (Passed)
	{
		std::puts("Poltergeist detection checks passed");
	}
	return Passed;
}
} // namespace PoltergeistDetectionTests
