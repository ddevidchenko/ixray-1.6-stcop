#include "../../../xrGame/Multiplayer/PoltergeistFlight.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace PoltergeistFlightTests
{
namespace
{
using namespace Multiplayer;
using Point = CreatureSteeringPoint;

constexpr f32 Tick = .02f;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool Near(f32 Left, f32 Right, f32 Tolerance = 1e-4f)
{
	return std::fabs(Left - Right) <= Tolerance;
}

bool Near(Point Left, Point Right, f32 Tolerance = 1e-4f)
{
	return Near(Left.X, Right.X, Tolerance) && Near(Left.Y, Right.Y, Tolerance) && Near(Left.Z, Right.Z, Tolerance);
}

PoltergeistGlide Glide(const std::vector<Point>& Route, Point From, u32 Cursor, f32 Speed, f32 Seconds)
{
	return GlideAlongRoute(From, Cursor, static_cast<u32>(Route.size()), Speed, Seconds, [&](u32 Index) { return Route[Index]; });
}

// An L-shaped route: 2 m along X, then 2 m along Z.
const std::vector<Point> Corner{{0.f, 0.f, 0.f}, {2.f, 0.f, 0.f}, {2.f, 0.f, 2.f}};

bool CheckSegment()
{
	const auto Step = Glide(Corner, {}, 0, 3.f, .5f);
	bool Passed = Expect("a glide travels the desired distance along its segment",
		Near(Step.Position, {1.5f, 0.f, 0.f}) && Step.Cursor == 0);
	Passed &= Expect("an unhindered glide reports the desired speed", Near(Step.Speed, 3.f));
	return Passed;
}

bool CheckCorners()
{
	const auto Turned = Glide(Corner, {1.5f, 0.f, 0.f}, 0, 2.f, .5f);
	bool Passed = Expect("a glide that reaches a waypoint turns onto the next segment with the distance left",
		Near(Turned.Position, {2.f, 0.f, .5f}) && Turned.Cursor == 1 && Near(Turned.Speed, 2.f));

	const std::vector<Point> Stairs{{0.f, 0.f, 0.f}, {.1f, 0.f, 0.f}, {.2f, 0.f, 0.f}, {.3f, 0.f, 0.f}, {2.f, 0.f, 0.f}};
	const auto Several = Glide(Stairs, {}, 0, 1.f, .5f);
	Passed &= Expect("one glide passes several short segments",
		Near(Several.Position, {.5f, 0.f, 0.f}) && Several.Cursor == 3);

	const std::vector<Point> Climb{{0.f, 0.f, 0.f}, {0.f, 3.f, 0.f}};
	Passed &= Expect("a glide follows the route's height as well",
		Near(Glide(Climb, {}, 0, 2.f, .5f).Position, {0.f, 1.f, 0.f}));

	const std::vector<Point> Repeated{{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {3.f, 0.f, 0.f}};
	const auto Through = Glide(Repeated, {.5f, 0.f, 0.f}, 0, 1.f, 1.f);
	Passed &= Expect("a waypoint repeated on the route is passed without dividing by its zero length",
		Near(Through.Position, {1.5f, 0.f, 0.f}) && Through.Cursor == 2 && Near(Through.Speed, 1.f));
	return Passed;
}

bool CheckArrival()
{
	const auto Arrived = Glide(Corner, {2.f, 0.f, 1.5f}, 1, 3.f, .5f);
	bool Passed = Expect("a glide that reaches the last waypoint stops on it instead of overshooting",
		Near(Arrived.Position, {2.f, 0.f, 2.f}) && Arrived.Cursor == 2 && Arrived.Speed == 0.f);

	const auto Exact = Glide(Corner, {2.f, 0.f, 1.f}, 1, 2.f, .5f);
	Passed &= Expect("a glide that ends exactly on the last waypoint has arrived",
		Near(Exact.Position, {2.f, 0.f, 2.f}) && Exact.Cursor == 2 && Exact.Speed == 0.f);

	bool Read = false;
	const auto Done = GlideAlongRoute(Point{2.f, 0.f, 2.f}, 2, 3, 3.f, .5f, [&](u32) {
		Read = true;
		return Point{};
	});
	Passed &= Expect("a finished route holds the poltergeist without reading a waypoint",
		!Read && Done.Position == Point{2.f, 0.f, 2.f} && Done.Cursor == 2 && Done.Speed == 0.f);
	return Passed;
}

bool CheckPassedWaypoints()
{
	// The route was built from a position the poltergeist has since left; it is already beyond the first waypoint.
	const std::vector<Point> Ahead{{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {4.f, 0.f, 0.f}};
	const auto Step = Glide(Ahead, {2.f, 0.f, 0.f}, 0, 1.f, .5f);
	bool Passed = Expect("a glide skips waypoints the poltergeist has already passed",
		Near(Step.Position, {2.5f, 0.f, 0.f}) && Step.Cursor == 1);

	const auto Behind = Glide(Corner, {-1.f, 0.f, 0.f}, 0, 1.f, .5f);
	Passed &= Expect("a poltergeist short of its first waypoint heads for the next one",
		Near(Behind.Position, {-.5f, 0.f, 0.f}) && Behind.Cursor == 0);
	return Passed;
}

bool CheckHolds()
{
	constexpr f32 Infinity = std::numeric_limits<f32>::infinity();
	const Point From{.5f, 0.f, 0.f};
	const auto Holds = [&](const PoltergeistGlide& Step) {
		return Step.Position == From && Step.Cursor == 0 && Step.Speed == 0.f;
	};
	bool Passed = Expect("a glide without speed or time holds position with zero speed",
		Holds(Glide(Corner, From, 0, 0.f, Tick)) && Holds(Glide(Corner, From, 0, -1.f, Tick)) &&
		Holds(Glide(Corner, From, 0, 3.f, 0.f)) && Holds(Glide(Corner, From, 0, 3.f, -Tick)));
	Passed &= Expect("non-finite speed, time or position holds position",
		Holds(Glide(Corner, From, 0, Infinity, Tick)) && Holds(Glide(Corner, From, 0, 3.f, Infinity)) &&
		Glide(Corner, {Infinity, 0.f, 0.f}, 0, 3.f, Tick).Speed == 0.f);

	bool Read = false;
	const auto Empty = GlideAlongRoute(From, 0, 0, 3.f, Tick, [&](u32) {
		Read = true;
		return Point{};
	});
	const auto Single = GlideAlongRoute(From, 0, 1, 3.f, Tick, [&](u32) {
		Read = true;
		return Point{};
	});
	Passed &= Expect("an empty or single-point route holds position without reading a waypoint",
		!Read && Empty.Position == From && Single.Position == From && Empty.Speed == 0.f && Single.Speed == 0.f);

	const std::vector<Point> Broken{{0.f, 0.f, 0.f}, {Infinity, 0.f, 0.f}};
	Passed &= Expect("a non-finite waypoint holds position", Holds(Glide(Broken, From, 0, 3.f, Tick)));
	return Passed;
}

bool CheckTicks()
{
	// The same second of flight as 50 worker ticks, as 60 frames and as one step.
	const std::vector<Point> Route{{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 1.f, 1.f}, {4.f, 1.f, 1.f}};
	const auto Fly = [&](u32 Steps, f32 Seconds) {
		PoltergeistGlide State{Route.front(), 0, 0.f};
		for (u32 Step = 0; Step < Steps; ++Step)
		{
			State = Glide(Route, State.Position, State.Cursor, 2.f, Seconds);
		}
		return State;
	};
	const auto Ticks = Fly(50, Tick);
	const auto Frames = Fly(60, 1.f / 60.f);
	const auto Once = Fly(1, 1.f);
	bool Passed = Expect("worker ticks, frames and one step glide to the same point",
		Near(Ticks.Position, Once.Position, 1e-3f) && Near(Frames.Position, Once.Position, 1e-3f) &&
		Ticks.Cursor == Once.Cursor && Frames.Cursor == Once.Cursor);
	Passed &= Expect("the glide covers two metres in one second at two metres per second",
		Ticks.Cursor == 1 && Near(Ticks.Position, {1.f, 1.f / std::sqrt(2.f), 1.f / std::sqrt(2.f)}, 1e-3f));
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckSegment();
	Passed &= CheckCorners();
	Passed &= CheckArrival();
	Passed &= CheckPassedWaypoints();
	Passed &= CheckHolds();
	Passed &= CheckTicks();
	if (Passed)
	{
		std::puts("Poltergeist flight checks passed");
	}
	return Passed;
}
}
