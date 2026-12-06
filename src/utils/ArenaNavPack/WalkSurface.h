#pragma once

#include "WalkGridGenerator.h"

#include <cmath>
#include <numeric>

// Collision geometry the walk-grid generator reasons about: upward faces in a spatial index,
// planes over the XZ plane, footprints, clipping and rail projection.
namespace Multiplayer::ArenaWalkGrid::Surface
{
using ArenaCollision::Triangle;

constexpr f64 ContactTolerance = 0.0001;
constexpr f64 SeamTolerance = 1e-9;

struct Footprint
{
	f64 MinX, MaxX, MinZ, MaxZ;

	bool Overlaps(const Footprint& Other) const
	{
		return MinX <= Other.MaxX && MaxX >= Other.MinX && MinZ <= Other.MaxZ && MaxZ >= Other.MinZ;
	}

	void Add(const Footprint& Other)
	{
		MinX = std::min(MinX, Other.MinX);
		MaxX = std::max(MaxX, Other.MaxX);
		MinZ = std::min(MinZ, Other.MinZ);
		MaxZ = std::max(MaxZ, Other.MaxZ);
	}
};

struct Position
{
	f64 X, Y, Z;
};

struct Plane
{
	f64 SlopeX, SlopeZ, Offset;

	f64 Height(f64 X, f64 Z) const { return SlopeX * X + SlopeZ * Z + Offset; }

	f64 Spread(const Footprint& Area) const
	{
		return (std::abs(SlopeX) * (Area.MaxX - Area.MinX) + std::abs(SlopeZ) * (Area.MaxZ - Area.MinZ)) * 0.5;
	}

	f64 Height(const Footprint& Area) const
	{
		return Height(std::midpoint(Area.MinX, Area.MaxX), std::midpoint(Area.MinZ, Area.MaxZ));
	}

	// Native pvCompress encoding of the plane's normal.
	u16 Pack() const;
};

f64 SlopeLimit(const StandingProfile& Profile);

struct Face
{
	const Triangle* Geometry;
	Footprint Area;
	f64 MinY, MaxY;
	// Supporting plane of an upward, non-obstacle face.
	std::optional<Plane> Surface;
	// The surface when it is shallow enough to stand on by itself.
	std::optional<Plane> Floor;
};

// Solid collision faces inside the arena, indexed by their XZ bounds.
class CollisionMesh
{
public:
	[[nodiscard]] static std::expected<CollisionMesh, GenerateIssue> Build(
		xr_span<const Triangle> Triangles, const ArenaCollision::MaterialTable& Materials, const GenerateSettings& Settings
	);

	std::vector<const Face*> Query(const Footprint& Area) const;

private:
	struct Branch
	{
		Footprint Area;
		std::size_t First, End;
		std::size_t Left, Right;
	};

	std::vector<Face> Faces;
	std::vector<Branch> Branches;

	std::size_t Partition(std::size_t First, std::size_t End);
	void Query(std::size_t Index, const Footprint& Area, std::vector<const Face*>& Hits) const;
};

struct Polygon
{
	xr_array<Position, 12> Points;
	std::size_t Size;
};

// Keep the part of a convex polygon where the signed distance is nonnegative.
template <class SignedDistance>
Polygon Clip(const Polygon& Input, const SignedDistance& Distance)
{
	Polygon Output{{}, 0};
	if (!Input.Size)
	{
		return Output;
	}
	Position Previous = Input.Points[Input.Size - 1];
	f64 Before = Distance(Previous);
	for (std::size_t Index = 0; Index < Input.Size; ++Index)
	{
		const Position Current = Input.Points[Index];
		const f64 After = Distance(Current);
		// A point exactly on the clip plane is already retained as a vertex.
		if ((Before < 0.0 && After > 0.0) || (Before > 0.0 && After < 0.0))
		{
			const f64 Fraction = Before / (Before - After);
			Output.Points[Output.Size++] = {std::lerp(Previous.X, Current.X, Fraction), std::lerp(Previous.Y, Current.Y, Fraction), std::lerp(Previous.Z, Current.Z, Fraction)};
		}
		if (After >= 0.0)
		{
			Output.Points[Output.Size++] = Current;
		}
		Previous = Current;
		Before = After;
	}
	return Output;
}

Polygon ClipFootprint(Polygon Input, const Footprint& Area);

struct Interval
{
	f64 First, Last;
};

struct Rail
{
	f64 X0, Z0, X1, Z1;
};

// The fraction of a rail whose XZ projection lies inside a face.
std::optional<Interval> ProjectRail(const Triangle& Face, f64 X0, f64 Z0, f64 X1, f64 Z1);

// Height changes the feet may make on the way: a step or a run up a steep face up to Up,
// a drop or a run down a steep face up to Down.
struct StepReach
{
	f64 Up, Down;
};

// The feet height and the height of the last walkable ground they stood on.
struct Feet
{
	f64 Height, Level;
};

// A stretch of a rail, as fractions from its start, where the feet rest on one face.
struct Piece
{
	f64 First, Last;
	const Face* Support;
};

// Walk the feet along a rail. At every point they rest on the highest upward face they can
// reach from the last walkable ground. Steep faces carry the feet only within the step reach.
// Fails where no face is in reach. Appends the pieces walked and returns the feet at the end.
std::optional<Feet> TraceRail(xr_span<const Face* const> Faces, const Rail& Path, Feet Start, StepReach Reach, std::vector<Piece>& Pieces);

// The area a body of the given half-width covers while moving between two centers.
Footprint Sweep(Point First, Point Last, f64 HalfWidth);
} // namespace Multiplayer::ArenaWalkGrid::Surface
