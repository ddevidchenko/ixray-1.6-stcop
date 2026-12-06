#include "WalkGridGenerator.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <numbers>
#include <numeric>
#include <sstream>
#include <tuple>

namespace Multiplayer::ArenaWalkGrid
{
namespace
{
using ArenaCollision::Triangle;

constexpr f64 ContactTolerance = 0.0001;
constexpr f64 SeamTolerance = 1e-9;
constexpr std::size_t NoBranch = std::numeric_limits<std::size_t>::max();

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
	bool IsFlat() const { return SlopeX == 0.0 && SlopeZ == 0.0; }

	f64 Spread(const Footprint& Area) const
	{
		return (std::abs(SlopeX) * (Area.MaxX - Area.MinX) + std::abs(SlopeZ) * (Area.MaxZ - Area.MinZ)) * 0.5;
	}

	f64 Height(const Footprint& Area) const
	{
		return Height(std::midpoint(Area.MinX, Area.MaxX), std::midpoint(Area.MinZ, Area.MaxZ));
	}

	bool Matches(const Plane& Other, const Footprint& Area) const
	{
		const Plane Delta{SlopeX - Other.SlopeX, SlopeZ - Other.SlopeZ, Offset - Other.Offset};
		return std::abs(Delta.Height(Area)) + Delta.Spread(Area) <= ContactTolerance;
	}

	u16 Pack() const
	{
		// Native pvCompress uses the ratios of the normal components on x+y+z=126.
		const f64 AbsX = std::abs(SlopeX), AbsZ = std::abs(SlopeZ);
		const f64 Scale = 126.0 / (1.0 + AbsX + AbsZ);
		u32 XBits = u32(AbsX * Scale), YBits = u32(Scale);
		if (XBits >= 64)
		{
			XBits = 127 - XBits;
			YBits = 127 - YBits;
		}
		return u16((XBits << 7) | YBits | (SlopeX > 0.0 ? 0x8000 : 0) | (SlopeZ > 0.0 ? 0x2000 : 0));
	}
};

Position FaceNormal(const Triangle& Face)
{
	const auto [A, B, C] = Face.Points;
	const Position U{f64(B.X) - A.X, f64(B.Y) - A.Y, f64(B.Z) - A.Z};
	const Position V{f64(C.X) - A.X, f64(C.Y) - A.Y, f64(C.Z) - A.Z};
	return {U.Y * V.Z - U.Z * V.Y, U.Z * V.X - U.X * V.Z, U.X * V.Y - U.Y * V.X};
}

f64 SlopeLimit(const StandingProfile& Profile)
{
	return std::tan(f64(Profile.MaxSlopeDegrees) * std::numbers::pi_v<f64> / 180.0);
}

// An upward face can carry a body from below, whatever its slope.
std::optional<Plane> FindSurface(Point Origin, Position Normal)
{
	if (Normal.Y <= 0.0)
	{
		return {};
	}
	const f64 SlopeX = -Normal.X / Normal.Y, SlopeZ = -Normal.Z / Normal.Y;
	return Plane{SlopeX, SlopeZ, Origin.Y - SlopeX * Origin.X - SlopeZ * Origin.Z};
}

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

struct Branch
{
	Footprint Area;
	std::size_t First, End;
	std::size_t Left = NoBranch, Right = NoBranch;
};

class CollisionMesh
{
public:
	[[nodiscard]] static std::expected<CollisionMesh, GenerateIssue> Build(
		xr_span<const Triangle> Triangles, const ArenaCollision::MaterialTable& Materials, const GenerateSettings& Settings
	)
	{
		CollisionMesh Mesh;
		const f64 MaxSlope = SlopeLimit(Settings.Standing);
		const auto& [Min, Max] = Settings.Arena;
		const Footprint Arena{Min.X, Max.X, Min.Z, Max.Z};
		for (std::size_t Index = 0; Index < Triangles.size(); ++Index)
		{
			const auto& Surface = Triangles[Index];
			const auto Material = Materials.find(Surface.MaterialId);
			if (Material == Materials.end() || Material->second.Dynamic)
			{
				return std::unexpected(GenerateIssue{GenerateError::InvalidMaterial, Index, Surface.MaterialId});
			}
			if (!std::ranges::all_of(Surface.Points, ArenaLadders::Finite))
			{
				return std::unexpected(GenerateIssue{GenerateError::InvalidTriangle, Index});
			}
			if (Material->second.Passable && !Material->second.ActorObstacle)
			{
				continue;
			}
			const auto [A, B, C] = Surface.Points;
			const Footprint Area{std::min({A.X, B.X, C.X}), std::max({A.X, B.X, C.X}), std::min({A.Z, B.Z, C.Z}), std::max({A.Z, B.Z, C.Z})};
			const f64 MinY = std::min({A.Y, B.Y, C.Y}), MaxY = std::max({A.Y, B.Y, C.Y});
			if (Area.Overlaps(Arena) && MinY <= Max.Y && MaxY >= Min.Y)
			{
				const auto Normal = FaceNormal(Surface);
				if (Normal.X == 0.0 && Normal.Y == 0.0 && Normal.Z == 0.0)
				{
					continue;
				}
				const auto Support = Material->second.ActorObstacle ? std::nullopt : FindSurface(A, Normal);
				const bool Shallow = Support && std::hypot(Support->SlopeX, Support->SlopeZ) <= MaxSlope;
				Mesh.Faces.push_back({&Surface, Area, MinY, MaxY, Support, Shallow ? Support : std::nullopt});
			}
		}
		if (!Mesh.Faces.empty())
		{
			Mesh.Partition(0, Mesh.Faces.size());
		}
		return Mesh;
	}

	std::vector<const Face*> Query(const Footprint& Area) const
	{
		std::vector<const Face*> Hits;
		if (!Branches.empty())
		{
			Query(0, Area, Hits);
		}
		return Hits;
	}

private:
	std::vector<Face> Faces;
	std::vector<Branch> Branches;

	std::size_t Partition(std::size_t First, std::size_t End)
	{
		auto Area = Faces[First].Area;
		for (auto Index = First + 1; Index < End; ++Index)
		{
			Area.Add(Faces[Index].Area);
		}
		const auto Index = Branches.size();
		Branches.push_back({Area, First, End});
		if (End - First > 8)
		{
			const auto Middle = First + (End - First) / 2;
			const bool SplitX = Area.MaxX - Area.MinX >= Area.MaxZ - Area.MinZ;
			std::ranges::nth_element(Faces.begin() + First, Faces.begin() + Middle, Faces.begin() + End, {}, [SplitX](const Face& Item)
									 { return SplitX ? Item.Area.MinX + Item.Area.MaxX : Item.Area.MinZ + Item.Area.MaxZ; });
			const auto Left = Partition(First, Middle);
			const auto Right = Partition(Middle, End);
			Branches[Index].Left = Left;
			Branches[Index].Right = Right;
		}
		return Index;
	}

	void Query(std::size_t Index, const Footprint& Area, std::vector<const Face*>& Hits) const
	{
		const auto& Branch = Branches[Index];
		if (!Branch.Area.Overlaps(Area))
		{
			return;
		}
		if (Branch.Left != NoBranch)
		{
			Query(Branch.Left, Area, Hits);
			Query(Branch.Right, Area, Hits);
			return;
		}
		for (auto Item = Branch.First; Item < Branch.End; ++Item)
		{
			if (Faces[Item].Area.Overlaps(Area))
			{
				Hits.push_back(&Faces[Item]);
			}
		}
	}
};

struct HalfPlane
{
	f64 X, Z, Offset;

	f64 Distance(f64 AlongX, f64 AlongZ) const { return X * AlongX + Z * AlongZ + Offset; }
	HalfPlane Opposite() const { return {-X, -Z, -Offset}; }

	bool Splits(const Footprint& Area) const
	{
		const auto Center = Distance(std::midpoint(Area.MinX, Area.MaxX), std::midpoint(Area.MinZ, Area.MaxZ));
		const f64 Spread = (std::abs(X) * (Area.MaxX - Area.MinX) + std::abs(Z) * (Area.MaxZ - Area.MinZ)) * 0.5;
		return std::abs(Center) < Spread;
	}
};

struct Polygon
{
	xr_array<Position, 12> Points;
	std::size_t Size;
};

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

Polygon ClipFootprint(Polygon Input, const Footprint& Area)
{
	Input = Clip(Input, [&](Position Value)
				 { return Value.X - Area.MinX; });
	Input = Clip(Input, [&](Position Value)
				 { return Area.MaxX - Value.X; });
	Input = Clip(Input, [&](Position Value)
				 { return Value.Z - Area.MinZ; });
	return Clip(Input, [&](Position Value)
				{ return Area.MaxZ - Value.Z; });
}

Polygon ClipSide(const Polygon& Input, const HalfPlane& Side)
{
	return Clip(Input, [&](Position Value)
				{ return Side.Distance(Value.X, Value.Z); });
}

struct Interval
{
	f64 First, Last;
};

std::optional<Interval> FloorHeights(const Footprint& Area, const Plane& Floor, const HalfPlane* Side)
{
	if (!Side)
	{
		const f64 Spread = Floor.Spread(Area), Height = Floor.Height(Area);
		return Interval{Height - Spread, Height + Spread};
	}
	const Polygon Boundary{{{{Area.MinX, 0, Area.MinZ}, {Area.MinX, 0, Area.MaxZ}, {Area.MaxX, 0, Area.MaxZ}, {Area.MaxX, 0, Area.MinZ}}}, 4};
	const auto Clipped = ClipSide(Boundary, *Side);
	if (!Clipped.Size)
	{
		return {};
	}
	const f64 Infinity = std::numeric_limits<f64>::infinity();
	Interval Range{Infinity, -Infinity};
	for (const Position Vertex : xr_span(Clipped.Points).first(Clipped.Size))
	{
		const f64 Height = Floor.Height(Vertex.X, Vertex.Z);
		Range.First = std::min(Range.First, Height);
		Range.Last = std::max(Range.Last, Height);
	}
	return Range;
}

// Height range of the part of a face inside a footprint, measured from a floor plane.
std::optional<Interval> RelativeHeights(const Face& Item, const Footprint& Area, const Plane& Floor, const HalfPlane* Side)
{
	const auto [A, B, C] = Item.Geometry->Points;
	Polygon Clipped = ClipFootprint({{{{A.X, A.Y, A.Z}, {B.X, B.Y, B.Z}, {C.X, C.Y, C.Z}}}, 3}, Area);
	if (Side)
	{
		Clipped = ClipSide(Clipped, *Side);
	}
	if (!Clipped.Size)
	{
		return {};
	}
	Interval Range{std::numeric_limits<f64>::infinity(), -std::numeric_limits<f64>::infinity()};
	for (const Position Vertex : xr_span(Clipped.Points).first(Clipped.Size))
	{
		const f64 Relative = Vertex.Y - Floor.Height(Vertex.X, Vertex.Z);
		Range.First = std::min(Range.First, Relative);
		Range.Last = std::max(Range.Last, Relative);
	}
	return Range;
}

bool Obstructs(const Face& Item, const Footprint& Area, const Plane& Floor, f64 Height, const Interval& Base, const HalfPlane* Side, f64 Contact)
{
	if (!Item.Area.Overlaps(Area) || Item.MaxY <= Base.First + Contact || Item.MinY > Base.Last + Height)
	{
		return false;
	}
	const auto Range = RelativeHeights(Item, Area, Floor, Side);
	return Range && Range->Last > Contact && Range->First <= Height;
}

std::optional<Interval> ProjectRail(const Triangle& Face, f64 X0, f64 Z0, f64 X1, f64 Z1)
{
	// Clip a footprint rail against the XZ half-planes of an upward face.
	Interval Range{0.0, 1.0};
	for (u32 Edge = 0; Edge < Face.Points.size(); ++Edge)
	{
		const auto A = Face.Points[Edge], B = Face.Points[(Edge + 1) % Face.Points.size()];
		const f64 Dx = f64(B.X) - A.X, Dz = f64(B.Z) - A.Z;
		const f64 Before = Dz * (X0 - A.X) - Dx * (Z0 - A.Z);
		const f64 After = Dz * (X1 - A.X) - Dx * (Z1 - A.Z);
		if (Before < 0.0 && After < 0.0)
		{
			return {};
		}
		if (Before < 0.0)
		{
			Range.First = std::max(Range.First, Before / (Before - After));
		}
		else if (After < 0.0)
		{
			Range.Last = std::min(Range.Last, Before / (Before - After));
		}
	}
	return Range.First <= Range.Last ? std::optional(Range) : std::nullopt;
}

struct Rail
{
	f64 X0, Z0, X1, Z1;

	Rail Reverse() const { return {X1, Z1, X0, Z0}; }
};

std::optional<Rail> ClipRail(Rail Path, const HalfPlane& Side)
{
	const f64 Start = Side.Distance(Path.X0, Path.Z0);
	const f64 End = Side.Distance(Path.X1, Path.Z1);
	if (Start <= 0.0 && End <= 0.0)
	{
		return {};
	}
	if (Start < 0.0 || End < 0.0)
	{
		const f64 Fraction = Start / (Start - End);
		const f64 X = std::lerp(Path.X0, Path.X1, Fraction), Z = std::lerp(Path.Z0, Path.Z1, Fraction);
		return Start < 0.0 ? Rail{X, Z, Path.X1, Path.Z1} : Rail{Path.X0, Path.Z0, X, Z};
	}
	return Path;
}

// Return the continuous supported fraction from the start of the rail.
f64 LeadingSupport(xr_span<const Face* const> Supports, const Rail& Path)
{
	std::vector<Interval> Coverage;
	for (const auto* Support : Supports)
	{
		if (const auto Range = ProjectRail(*Support->Geometry, Path.X0, Path.Z0, Path.X1, Path.Z1))
		{
			Coverage.push_back(*Range);
		}
	}
	std::ranges::sort(Coverage, {}, &Interval::First);
	f64 Covered = 0.0;
	for (const auto& Range : Coverage)
	{
		if (Range.First > Covered + SeamTolerance)
		{
			break;
		}
		Covered = std::max(Covered, Range.Last);
	}
	return Covered;
}

bool ValidBox(const WorldBox& Box)
{
	const auto& [Min, Max] = Box;
	return ArenaLadders::Finite(Min) && ArenaLadders::Finite(Max) && Min.X < Max.X && Min.Y < Max.Y && Min.Z < Max.Z;
}

bool Contains(const WorldBox& Box, Point P)
{
	const auto& [Min, Max] = Box;
	return P.X >= Min.X && P.X <= Max.X && P.Y >= Min.Y && P.Y <= Max.Y && P.Z >= Min.Z && P.Z <= Max.Z;
}

struct TraversalRules
{
	const WorldBox& Arena;
	xr_span<const WorldBox> Excluded;
	// Faces within this height of a floor plane touch it rather than rise above it.
	f64 Contact;
};

Footprint Sweep(Point First, Point Last, f64 HalfWidth)
{
	return {std::min(First.X, Last.X) - HalfWidth, std::max(First.X, Last.X) + HalfWidth, std::min(First.Z, Last.Z) - HalfWidth, std::max(First.Z, Last.Z) + HalfWidth};
}

enum class SweepAxis
{
	X,
	Z,
	Both
};

template <class Predicate>
bool CheckRails(const Footprint& Area, SweepAxis Axis, const Predicate& Check)
{
	if (Axis != SweepAxis::Z)
	{
		for (f64 Z : {Area.MinZ, std::midpoint(Area.MinZ, Area.MaxZ), Area.MaxZ})
		{
			if (!Check(Rail{Area.MinX, Z, Area.MaxX, Z}))
			{
				return false;
			}
		}
	}
	if (Axis != SweepAxis::X)
	{
		for (f64 X : {Area.MinX, std::midpoint(Area.MinX, Area.MaxX), Area.MaxX})
		{
			if (!Check(Rail{X, Area.MinZ, X, Area.MaxZ}))
			{
				return false;
			}
		}
	}
	return true;
}

bool SweepClear(const Footprint& Area, const Plane& Base, f64 BodyHeight, xr_span<const Face* const> Faces, const TraversalRules& Rules, const HalfPlane* Side = nullptr)
{
	const auto& [Min, Max] = Rules.Arena;
	const auto BaseRange = FloorHeights(Area, Base, Side);
	if (!BaseRange)
	{
		return true;
	}
	if (Area.MinX < Min.X || Area.MaxX > Max.X || Area.MinZ < Min.Z || Area.MaxZ > Max.Z ||
		BaseRange->First < Min.Y || BaseRange->Last + BodyHeight > Max.Y)
	{
		return false;
	}
	for (const auto& Box : Rules.Excluded)
	{
		const Footprint Extent{Box.Minimum.X, Box.Maximum.X, Box.Minimum.Z, Box.Maximum.Z};
		if (!Area.Overlaps(Extent))
		{
			continue;
		}
		const Footprint Overlap{std::max(Area.MinX, Extent.MinX), std::min(Area.MaxX, Extent.MaxX), std::max(Area.MinZ, Extent.MinZ), std::min(Area.MaxZ, Extent.MaxZ)};
		const auto LocalRange = Side ? FloorHeights(Overlap, Base, Side) : BaseRange;
		if (LocalRange && Box.Minimum.Y <= LocalRange->Last + BodyHeight && Box.Maximum.Y >= LocalRange->First)
		{
			return false;
		}
	}
	return std::ranges::none_of(Faces, [&](const Face* Face)
								{ return Obstructs(*Face, Area, Base, BodyHeight, *BaseRange, Side, Rules.Contact); });
}

// An upward face supports a plane when its part inside the footprint stays within contact height.
// The plane carries the slope limit, so rough ground may include short steep facets.
std::vector<const Face*> SupportingFaces(const Footprint& Area, const Plane& Floor, xr_span<const Face* const> Faces, f64 Contact, const HalfPlane* Side = nullptr)
{
	std::vector<const Face*> Supports;
	for (const auto* Face : Faces)
	{
		if (!Face->Surface || !Face->Area.Overlaps(Area))
		{
			continue;
		}
		const auto Range = RelativeHeights(*Face, Area, Floor, Side);
		if (Range && std::max(-Range->First, Range->Last) <= Contact)
		{
			Supports.push_back(Face);
		}
	}
	return Supports;
}

bool CanFollowSinglePlane(const Footprint& Area, const Plane& Floor, SweepAxis Axis, xr_span<const Face* const> Faces, f64 BodyHeight, const TraversalRules& Rules)
{
	if (!SweepClear(Area, Floor, BodyHeight, Faces, Rules))
	{
		return false;
	}
	const auto Supports = SupportingFaces(Area, Floor, Faces, Rules.Contact);
	return CheckRails(Area, Axis, [&](const Rail& Path)
					  { return LeadingSupport(Supports, Path) >= 1.0 - SeamTolerance; });
}

bool HasJoinedSupport(const Footprint& Area, SweepAxis Axis, const HalfPlane& FirstSide, xr_span<const Face* const> FirstSupports, xr_span<const Face* const> SecondSupports)
{
	const auto SecondSide = FirstSide.Opposite();
	return CheckRails(Area, Axis, [&](const Rail& Path)
					  {
		const f64 Start = FirstSide.Distance(Path.X0, Path.Z0);
		const f64 End = FirstSide.Distance(Path.X1, Path.Z1);
		if (std::abs(Start) <= SeamTolerance && std::abs(End) <= SeamTolerance)
		{
			// A rail along the join can use support from either side at the shared height.
			std::vector<const Face*> Shared(FirstSupports.begin(), FirstSupports.end());
			Shared.insert(Shared.end(), SecondSupports.begin(), SecondSupports.end());
			return LeadingSupport(Shared, Path) >= 1.0 - SeamTolerance;
		}
		const auto First = ClipRail(Path, FirstSide);
		const auto Second = ClipRail(Path, SecondSide);
		return (!First || LeadingSupport(FirstSupports, *First) >= 1.0 - SeamTolerance) &&
			(!Second || LeadingSupport(SecondSupports, *Second) >= 1.0 - SeamTolerance); });
}

bool CanJoin(const Footprint& Area, SweepAxis Axis, xr_span<const Face* const> Faces, const Rail& Centers, const Plane& First, const Plane& Second, bool EndOnSecond, f64 BodyHeight, const TraversalRules& Rules)
{
	const f64 X = First.SlopeX - Second.SlopeX, Z = First.SlopeZ - Second.SlopeZ;
	if (X == 0.0 && Z == 0.0)
	{
		return false;
	}
	// Nonparallel supports meet along an XZ line. Coverage must meet at that line,
	// which rules out seams with a gap or a height discontinuity.
	const f64 Scale = std::hypot(X, Z);
	const HalfPlane Seam{X / Scale, Z / Scale, (First.Offset - Second.Offset) / Scale};
	if (!Seam.Splits(Area))
	{
		return false;
	}
	const auto FirstSupports = SupportingFaces(Area, First, Faces, Rules.Contact);
	const auto SecondSupports = SupportingFaces(Area, Second, Faces, Rules.Contact);
	const auto Fits = [&](const HalfPlane& FirstSide)
	{
		const auto SecondSide = FirstSide.Opposite();
		const auto& EndSide = EndOnSecond ? SecondSide : FirstSide;
		if (FirstSide.Distance(Centers.X0, Centers.Z0) < -ContactTolerance ||
			EndSide.Distance(Centers.X1, Centers.Z1) < -ContactTolerance)
		{
			return false;
		}
		return HasJoinedSupport(Area, Axis, FirstSide, FirstSupports, SecondSupports) &&
			   SweepClear(Area, First, BodyHeight, Faces, Rules, &FirstSide) &&
			   SweepClear(Area, Second, BodyHeight, Faces, Rules, &SecondSide);
	};
	return Fits(Seam) || Fits(Seam.Opposite());
}

// Rough ground has no shared plane between neighboring centers. Each half of the sweep
// rests on its own center's plane, and the planes stay within contact height at the bisector.
bool CanBlend(const Footprint& Area, SweepAxis Axis, xr_span<const Face* const> Faces, const Rail& Centers, const Plane& First, const Plane& Second, f64 BodyHeight, const TraversalRules& Rules)
{
	const f64 MidX = std::midpoint(Centers.X0, Centers.X1), MidZ = std::midpoint(Centers.Z0, Centers.Z1);
	const Position Ends[]{
		Axis == SweepAxis::X ? Position{MidX, 0, Area.MinZ} : Position{Area.MinX, 0, MidZ},
		Axis == SweepAxis::X ? Position{MidX, 0, Area.MaxZ} : Position{Area.MaxX, 0, MidZ}};
	if (std::ranges::any_of(Ends, [&](Position End)
							{ return std::abs(First.Height(End.X, End.Z) - Second.Height(End.X, End.Z)) > Rules.Contact; }))
	{
		return false;
	}
	const f64 Dx = Centers.X1 - Centers.X0, Dz = Centers.Z1 - Centers.Z0, Length = std::hypot(Dx, Dz);
	const HalfPlane FirstSide{-Dx / Length, -Dz / Length, (Dx * MidX + Dz * MidZ) / Length};
	const auto SecondSide = FirstSide.Opposite();
	const auto FirstSupports = SupportingFaces(Area, First, Faces, Rules.Contact, &FirstSide);
	const auto SecondSupports = SupportingFaces(Area, Second, Faces, Rules.Contact, &SecondSide);
	return HasJoinedSupport(Area, Axis, FirstSide, FirstSupports, SecondSupports) &&
		   SweepClear(Area, First, BodyHeight, Faces, Rules, &FirstSide) &&
		   SweepClear(Area, Second, BodyHeight, Faces, Rules, &SecondSide);
}

bool CanFollowPlane(const Footprint& Area, const Plane& Floor, SweepAxis Axis, xr_span<const Face* const> Faces, const Rail& Centers, f64 BodyHeight, const TraversalRules& Rules)
{
	if (CanFollowSinglePlane(Area, Floor, Axis, Faces, BodyHeight, Rules))
	{
		return true;
	}
	// A stationary footprint or a path whose centers stay on one plane can still overhang a joined plane.
	return std::ranges::any_of(Faces, [&](const Face* Face)
							   { return Face->Floor && CanJoin(Area, Axis, Faces, Centers, Floor, *Face->Floor, false, BodyHeight, Rules); });
}

// Rough ground has no single supporting face. Fit a plane to the highest upward support within
// reach of the candidate face at nine points across the footprint. Support that lies on the
// center's top face keeps that face's exact plane.
std::optional<Plane> FitSurface(const Footprint& Area, const Plane& Candidate, xr_span<const Face* const> Faces, f64 Reach, f64 MaxSlope)
{
	struct Sample
	{
		f64 X, Z, Y;
	};
	const f64 CenterX = std::midpoint(Area.MinX, Area.MaxX), CenterZ = std::midpoint(Area.MinZ, Area.MaxZ);
	xr_array<Sample, 9> Samples;
	std::optional<Plane> CenterSurface;
	std::size_t Count = 0;
	for (const f64 X : {Area.MinX, CenterX, Area.MaxX})
	{
		for (const f64 Z : {Area.MinZ, CenterZ, Area.MaxZ})
		{
			const f64 Expected = Candidate.Height(X, Z);
			const Face* Top = nullptr;
			for (const auto* Face : Faces)
			{
				if (Face->Surface && ProjectRail(*Face->Geometry, X, Z, X, Z))
				{
					const f64 Y = Face->Surface->Height(X, Z);
					if (std::abs(Y - Expected) <= Reach && (!Top || Y > Top->Surface->Height(X, Z)))
					{
						Top = Face;
					}
				}
			}
			if (!Top)
			{
				return {};
			}
			if (X == CenterX && Z == CenterZ)
			{
				CenterSurface = Top->Surface;
			}
			Samples[Count++] = {X, Z, Top->Surface->Height(X, Z)};
		}
	}
	if (std::ranges::all_of(Samples, [&](const Sample& Item)
							{ return std::abs(Item.Y - CenterSurface->Height(Item.X, Item.Z)) <= ContactTolerance; }))
	{
		return std::hypot(CenterSurface->SlopeX, CenterSurface->SlopeZ) <= MaxSlope ? CenterSurface : std::nullopt;
	}
	// The samples form a symmetric grid, so the least-squares slopes separate by axis.
	f64 SumY = 0.0, SumXY = 0.0, SumZY = 0.0, SumXX = 0.0, SumZZ = 0.0;
	for (const auto& [X, Z, Y] : Samples)
	{
		const f64 U = X - CenterX, V = Z - CenterZ;
		SumY += Y;
		SumXY += U * Y;
		SumZY += V * Y;
		SumXX += U * U;
		SumZZ += V * V;
	}
	const f64 SlopeX = SumXY / SumXX, SlopeZ = SumZY / SumZZ;
	if (std::hypot(SlopeX, SlopeZ) > MaxSlope)
	{
		return {};
	}
	return Plane{SlopeX, SlopeZ, SumY / f64(Samples.size()) - SlopeX * CenterX - SlopeZ * CenterZ};
}

using Cell = std::pair<u32, u32>;

std::optional<Cell> LastCell(const GenerateSettings& Settings)
{
	const auto& [Min, Max] = Settings.Arena;
	const auto& Profile = Settings.Standing;
	const auto& Crouch = Settings.Crouching;
	if (!ValidBox(Settings.Arena) || !std::isfinite(Settings.CellSize) || Settings.CellSize <= 0.f ||
		!(std::isfinite(Profile.HalfWidth) && Profile.HalfWidth > 0.f && std::isfinite(Profile.Height) && Profile.Height > 0.f) ||
		(Crouch && !ArenaNavigation::ValidStanceProfile({{Profile.HalfWidth, Profile.Height}, *Crouch})) ||
		!(Profile.MaxSlopeDegrees >= 0.f && Profile.MaxSlopeDegrees < 90.f) ||
		!std::isfinite(Settings.Steps.MaxUp) || Settings.Steps.MaxUp < 0.f ||
		!std::isfinite(Settings.Steps.MaxDown) || Settings.Steps.MaxDown < 0.f ||
		!std::isfinite(Settings.HeightTolerance) || Settings.HeightTolerance < 0.f ||
		!std::isfinite(Settings.Roughness) || Settings.Roughness < 0.f)
	{
		return {};
	}
	const f64 SizeX = (f64(Max.X) - Min.X) / Settings.CellSize, SizeZ = (f64(Max.Z) - Min.Z) / Settings.CellSize;
	if (SizeX > std::numeric_limits<f32>::max() || SizeZ > std::numeric_limits<f32>::max() ||
		!ArenaNavigation::GridExtentsFit(f32(SizeX), f32(SizeZ)))
	{
		return {};
	}
	// Distinct centers must remain distinct when stored as native float coordinates.
	for (const f32 Extreme : {std::max(std::abs(Min.X), std::abs(Max.X)), std::max(std::abs(Min.Z), std::abs(Max.Z))})
	{
		const f32 Spacing = std::nextafter(Extreme, std::numeric_limits<f32>::infinity()) - Extreme;
		if (Spacing > Settings.CellSize)
		{
			return {};
		}
	}
	return Cell{u32(SizeX), u32(SizeZ)};
}

enum class Stance
{
	Standing,
	Crouching
};

struct Layer
{
	Point Center;
	Plane Floor;
	bool Standing = false;
	bool Crouching = false;
	u32 Node = NoNode;

	bool Supports(Stance Pose) const
	{
		return Pose == Stance::Standing ? Standing : Crouching;
	}
};

bool CanStep(const Layer& First, const Layer& Last, const Footprint& Area, SweepAxis Axis, xr_span<const Face* const> Faces, BodyDimensions Body, const TraversalRules& Rules)
{
	const bool Up = First.Center.Y < Last.Center.Y;
	const auto& Lower = Up ? First : Last;
	const auto& Upper = Up ? Last : First;
	const f64 Rise = Upper.Floor.Height(Area) - Lower.Floor.Height(Area);
	const auto LowerFootprint = Sweep(Lower.Center, Lower.Center, Body.HalfWidth);
	// A lift (or settle) occupies the whole vertical column at the lower tread.
	// The horizontal part moves at upper tread height and can touch the riser at the feet.
	if (!SweepClear(LowerFootprint, Lower.Floor, f64(Body.Height) + Rise, Faces, Rules) ||
		!SweepClear(Area, Upper.Floor, Body.Height, Faces, Rules))
	{
		return false;
	}
	const auto LowSupports = SupportingFaces(Area, Lower.Floor, Faces, Rules.Contact);
	const auto HighSupports = SupportingFaces(Area, Upper.Floor, Faces, Rules.Contact);
	const bool LowAtStart = Axis == SweepAxis::X ? Lower.Center.X < Upper.Center.X : Lower.Center.Z < Upper.Center.Z;
	// Each rail must run continuously from the lower tread into the upper tread.
	return CheckRails(Area, Axis, [&](const Rail& Path)
					  {
		const auto LowPath = LowAtStart ? Path : Path.Reverse();
		return LeadingSupport(LowSupports, LowPath) + LeadingSupport(HighSupports, LowPath.Reverse()) >= 1.0 - SeamTolerance; });
}

struct Location
{
	Cell Column;
	std::size_t Index;
};

class SeedFlood
{
public:
	SeedFlood(const CollisionMesh& Mesh, const GenerateSettings& Settings, xr_span<const WorldBox> Excluded, Cell Last)
		: Mesh(Mesh), Settings(Settings), Rules{Settings.Arena, Excluded, ContactTolerance + Settings.Roughness}, Last(Last) {}

	[[nodiscard]] std::expected<std::vector<BakedNode>, GenerateIssue> Run(
		xr_span<const Point> Seeds, xr_span<const Point> Required
	)
	{
		for (std::size_t Index = 0; Index < Seeds.size(); ++Index)
		{
			const auto Picked = Find(Seeds[Index]);
			if (!Picked)
			{
				return std::unexpected(GenerateIssue{Picked.error(), Index});
			}
			if (Visit(*Picked) == NoNode)
			{
				return std::unexpected(GenerateIssue{GenerateError::NodeLimit});
			}
		}
		// Native slots are left, forward, right, back (−X, +Z, +X, −Z).
		constexpr xr_array<xr_array<s32, 2>, 4> Directions{{{-1, 0}, {0, 1}, {1, 0}, {0, -1}}};
		for (std::size_t Index = 0; Index < Pending.size(); ++Index)
		{
			const auto Current = Pending[Index];
			const auto& Origin = Layers(Current.Column)[Current.Index];
			for (u32 Slot = 0; Slot < Directions.size(); ++Slot)
			{
				const auto [Dx, Dz] = Directions[Slot];
				const s32 NextX = s32(Current.Column.first) + Dx, NextZ = s32(Current.Column.second) + Dz;
				if (NextX < 0 || NextZ < 0 || u32(NextX) > Last.first || u32(NextZ) > Last.second)
				{
					continue;
				}
				const Cell Next{u32(NextX), u32(NextZ)};
				const auto& Nearby = Layers(Next);
				// A node that admits both poses allows a stance change before starting the next sweep.
				for (const Stance Pose : {Stance::Standing, Stance::Crouching})
				{
					if (!Origin.Supports(Pose))
					{
						continue;
					}
					const auto Match = FindNeighbor(Origin, Nearby, Dx ? SweepAxis::X : SweepAxis::Z, Pose);
					if (!Match)
					{
						continue;
					}
					const u32 Node = Visit({Next, *Match});
					if (Node == NoNode)
					{
						return std::unexpected(GenerateIssue{GenerateError::NodeLimit});
					}
					auto& From = Nodes[Origin.Node];
					auto& Links = Pose == Stance::Standing ? From.Links : From.Crouch->Links;
					Links[Slot] = Node;
				}
			}
		}
		for (std::size_t Index = 0; Index < Required.size(); ++Index)
		{
			const auto Picked = Find(Required[Index]);
			if (!Picked || Layers(Picked->Column)[Picked->Index].Node == NoNode)
			{
				return std::unexpected(GenerateIssue{GenerateError::UnreachableRequired, Index});
			}
		}
		return std::move(Nodes);
	}

private:
	const CollisionMesh& Mesh;
	const GenerateSettings& Settings;
	TraversalRules Rules;
	Cell Last;
	std::map<Cell, std::vector<Layer>> Columns;
	std::vector<Location> Pending;
	std::vector<BakedNode> Nodes;

	std::optional<std::size_t> FindNeighbor(const Layer& Origin, xr_span<const Layer> Nearby, SweepAxis Axis, Stance Pose) const
	{
		if (Nearby.empty())
		{
			return {};
		}
		const auto& Target = Nearby.front().Center;
		const BodyDimensions Body = Pose == Stance::Standing ? BodyDimensions{Settings.Standing.HalfWidth, Settings.Standing.Height} : *Settings.Crouching;
		const auto Area = Sweep(Origin.Center, Target, Body.HalfWidth);
		const Rail Centers{Origin.Center.X, Origin.Center.Z, Target.X, Target.Z};
		const auto Faces = Mesh.Query(Area);
		const auto Match = std::ranges::find_if(Nearby, [&](const Layer& Option)
												{ return Option.Supports(Pose) && Origin.Floor.Matches(Option.Floor, Area); });
		if (Match != Nearby.end() && CanFollowPlane(Area, Origin.Floor, Axis, Faces, Centers, Body.Height, Rules))
		{
			return std::size_t(Match - Nearby.begin());
		}

		std::optional<std::size_t> Join;
		for (std::size_t Index = 0; Index < Nearby.size(); ++Index)
		{
			const auto& Target = Nearby[Index];
			if (Target.Supports(Pose) && CanJoin(Area, Axis, Faces, Centers, Origin.Floor, Target.Floor, true, Body.Height, Rules))
			{
				if (Join)
				{
					return {};
				}
				Join = Index;
			}
		}
		if (!Join && Settings.Roughness > 0.f)
		{
			for (std::size_t Index = 0; Index < Nearby.size(); ++Index)
			{
				if (Nearby[Index].Supports(Pose) && CanBlend(Area, Axis, Faces, Centers, Origin.Floor, Nearby[Index].Floor, Body.Height, Rules))
				{
					if (Join)
					{
						return {};
					}
					Join = Index;
				}
			}
		}
		// Planar treads step between flat floors. Rough ground steps between any standing planes,
		// with the rise measured halfway between the centers.
		const auto Steppable = [&](const Plane& Floor)
		{
			return Settings.Roughness > 0.f || Floor.IsFlat();
		};
		const bool StepsEnabled = Steppable(Origin.Floor) && (Settings.Steps.MaxUp > 0.f || Settings.Steps.MaxDown > 0.f);
		if (Join || !StepsEnabled)
		{
			return Join;
		}

		// Native adjacency has one slot per direction. Prefer the least height change
		// among clear steps and leave a tie unresolved.
		std::optional<std::size_t> Best;
		f64 BestRise = std::numeric_limits<f64>::infinity();
		bool Tied = false;
		for (std::size_t Index = 0; Index < Nearby.size(); ++Index)
		{
			const auto& Target = Nearby[Index];
			if (!Target.Supports(Pose) || !Steppable(Target.Floor))
			{
				continue;
			}
			const f64 Delta = Target.Floor.Height(Area) - Origin.Floor.Height(Area);
			const f64 Rise = std::abs(Delta);
			const f64 Limit = Delta > 0.0 ? Settings.Steps.MaxUp : Settings.Steps.MaxDown;
			if (Rise <= ContactTolerance || Rise > Limit || Rise > BestRise + ContactTolerance ||
				!CanStep(Origin, Target, Area, Axis, Faces, Body, Rules))
			{
				continue;
			}
			Tied = std::abs(BestRise - Rise) <= ContactTolerance;
			if (Rise < BestRise)
			{
				BestRise = Rise;
				Best = Index;
			}
		}
		return Tied ? std::nullopt : Best;
	}

	std::vector<Layer>& Layers(Cell Id)
	{
		const auto [Column, Inserted] = Columns.try_emplace(Id);
		auto& Result = Column->second;
		if (!Inserted)
		{
			return Result;
		}
		const auto& Min = Settings.Arena.Minimum;
		const f32 X = f32(f64(Min.X) + f64(Id.first) * Settings.CellSize);
		const f32 Z = f32(f64(Min.Z) + f64(Id.second) * Settings.CellSize);
		const Point At{X, 0.f, Z};
		const Footprint StandingArea = Sweep(At, At, Settings.Standing.HalfWidth);
		const auto& Crouch = Settings.Crouching;
		const auto CrouchingArea = Crouch ? Sweep(At, At, Crouch->HalfWidth) : Footprint{};
		// The narrower footprint reuses the candidates from the standing query.
		const auto Faces = Mesh.Query(StandingArea);
		// Fitted support may tilt up to the slope limit across the footprint.
		const f64 MaxSlope = SlopeLimit(Settings.Standing);
		const f64 Reach = Rules.Contact + MaxSlope * std::hypot(Settings.Standing.HalfWidth, Settings.Standing.HalfWidth);
		std::vector<Layer> Candidates;
		for (const auto* Face : Faces)
		{
			if (Face->Floor && ProjectRail(*Face->Geometry, X, Z, X, Z))
			{
				const auto Floor = Settings.Roughness > 0.f ? FitSurface(StandingArea, *Face->Floor, Faces, Reach, MaxSlope) : Face->Floor;
				const f64 Y = Floor ? Floor->Height(X, Z) : 0.0;
				if (Floor && Y >= Min.Y && Y <= Settings.Arena.Maximum.Y)
				{
					Candidates.push_back({{X, f32(Y), Z}, *Floor});
				}
			}
		}
		std::ranges::sort(Candidates, {}, [](const Layer& Candidate)
						  { return std::tuple(Candidate.Center.Y, Candidate.Floor.SlopeX, Candidate.Floor.SlopeZ, Candidate.Floor.Offset); });
		const Rail Center{X, Z, X, Z};
		for (auto Candidate : Candidates)
		{
			if (!Result.empty() && Result.back().Floor.Matches(Candidate.Floor, StandingArea))
			{
				continue;
			}
			Candidate.Standing = CanFollowPlane(StandingArea, Candidate.Floor, SweepAxis::Both, Faces, Center, Settings.Standing.Height, Rules);
			Candidate.Crouching = Crouch && CanFollowPlane(CrouchingArea, Candidate.Floor, SweepAxis::Both, Faces, Center, Crouch->Height, Rules);
			if (!Candidate.Standing && !Candidate.Crouching)
			{
				continue;
			}
			// Rough support within contact height of a kept layer is the same walkable surface.
			// The body rests on its highest support unless that would lose a stance.
			if (!Result.empty() && Settings.Roughness > 0.f && f64(Candidate.Center.Y) - Result.back().Center.Y <= Rules.Contact)
			{
				auto& Previous = Result.back();
				if ((Candidate.Standing || !Previous.Standing) && (Candidate.Crouching || !Previous.Crouching))
				{
					Previous = Candidate;
				}
				continue;
			}
			if (!Result.empty() && std::abs(f64(Result.back().Center.Y) - Candidate.Center.Y) <= ContactTolerance)
			{
				auto& Previous = Result.back();
				const auto Joins = [&](const Footprint& Area, f64 Height)
				{
					return CanJoin(Area, SweepAxis::Both, Faces, Center, Previous.Floor, Candidate.Floor, true, Height, Rules);
				};
				// Keep a single node at a proven seam using a plane that preserves both candidates' stances.
				if ((Previous.Standing && Candidate.Standing && Joins(StandingArea, Settings.Standing.Height)) ||
					(Previous.Crouching && Candidate.Crouching && Joins(CrouchingArea, Crouch->Height)))
				{
					if ((!Candidate.Standing || Previous.Standing) && (!Candidate.Crouching || Previous.Crouching))
					{
						continue;
					}
					Previous = Candidate;
					continue;
				}
			}
			Result.push_back(Candidate);
		}
		return Result;
	}

	std::expected<Location, GenerateError> Find(Point World)
	{
		if (!ArenaLadders::Finite(World) || !Contains(Settings.Arena, World))
		{
			return std::unexpected(GenerateError::InvalidSeed);
		}
		const auto& Min = Settings.Arena.Minimum;
		const Cell Target{u32(std::round((f64(World.X) - Min.X) / Settings.CellSize)), u32(std::round((f64(World.Z) - Min.Z) / Settings.CellSize))};
		if (Target.first > Last.first || Target.second > Last.second)
		{
			return std::unexpected(GenerateError::InvalidSeed);
		}
		const auto& Column = Layers(Target);
		f64 Best = std::numeric_limits<f64>::infinity();
		std::optional<std::size_t> Match;
		bool Tied = false;
		for (std::size_t Index = 0; Index < Column.size(); ++Index)
		{
			const f64 Distance = std::abs(f64(Column[Index].Center.Y) - World.Y);
			if (Distance > Settings.HeightTolerance)
			{
				continue;
			}
			if (Distance < Best)
			{
				Tied = Best - Distance <= ContactTolerance;
				Best = Distance;
				Match = Index;
			}
			else if (Distance - Best <= ContactTolerance)
			{
				Tied = true;
			}
		}
		if (Tied)
		{
			return std::unexpected(GenerateError::AmbiguousSeed);
		}
		if (!Match)
		{
			return std::unexpected(GenerateError::InvalidSeed);
		}
		return Location{Target, *Match};
	}

	u32 Visit(Location Item)
	{
		auto& Candidate = Layers(Item.Column)[Item.Index];
		if (Candidate.Node != NoNode)
		{
			return Candidate.Node;
		}
		if (Nodes.size() >= MaxWritableNodes(11))
		{
			return NoNode;
		}
		Candidate.Node = u32(Nodes.size());
		Nodes.push_back({Candidate.Center, Candidate.Floor.Pack(), 0, 0});
		if (Candidate.Crouching)
		{
			Nodes.back().Crouch = CrouchTraversal{!Candidate.Standing};
		}
		Pending.push_back(Item);
		return Candidate.Node;
	}
};
} // namespace

std::expected<std::vector<BakedNode>, GenerateIssue> Generate(
	xr_span<const ArenaCollision::Triangle> Triangles, const ArenaCollision::MaterialTable& Materials, const GenerateSettings& Settings, xr_span<const Point> Seeds, xr_span<const Point> Required, xr_span<const WorldBox> Excluded
)
{
	const auto Last = LastCell(Settings);
	if (!Last)
	{
		return std::unexpected(GenerateIssue{GenerateError::InvalidSettings});
	}
	if (Seeds.empty())
	{
		return std::unexpected(GenerateIssue{GenerateError::MissingSeeds});
	}
	for (std::size_t Index = 0; Index < Excluded.size(); ++Index)
	{
		if (!ValidBox(Excluded[Index]))
		{
			return std::unexpected(GenerateIssue{GenerateError::InvalidExclusion, Index});
		}
	}
	const auto Mesh = CollisionMesh::Build(Triangles, Materials, Settings);
	if (!Mesh)
	{
		return std::unexpected(Mesh.error());
	}
	return SeedFlood(*Mesh, Settings, Excluded, *Last).Run(Seeds, Required);
}

std::string SerializeGeneratedNodes(xr_span<const BakedNode> Nodes, std::optional<ArenaNavigation::StanceProfile> Profile)
{
	std::ostringstream Output;
	Output.imbue(std::locale::classic());
	const bool HasCrouch = Profile || std::ranges::any_of(Nodes, [](const BakedNode& Node)
											   { return Node.Crouch.has_value(); });
	const char Version = Profile ? '3' : (HasCrouch ? '2' : '1');
	Output << std::setprecision(std::numeric_limits<f32>::max_digits10) << "arena_baked_nodes " << Version << " 0 0 -";
	if (Profile)
	{
		const auto& [Standing, Crouching] = *Profile;
		Output << " profile " << Standing.HalfWidth << ' ' << Standing.Height << ' ' << Crouching.HalfWidth << ' ' << Crouching.Height;
	}
	Output << '\n';
	const auto WriteLinks = [&](const xr_array<u32, 4>& Links)
	{
		for (u32 Link : Links)
		{
			if (Link == NoNode)
			{
				Output << " -";
			}
			else
			{
				Output << ' ' << Link;
			}
		}
	};
	for (const auto& Node : Nodes)
	{
		const auto [X, Y, Z] = Node.Position;
		Output << X << ' ' << Y << ' ' << Z << ' ' << Node.Plane << " 0 0";
		WriteLinks(Node.Links);
		if (Node.Crouch)
		{
			Output << (Node.Crouch->Required ? " crouching" : " both");
			WriteLinks(Node.Crouch->Links);
		}
		else if (HasCrouch)
		{
			Output << " standing - - - -";
		}
		Output << '\n';
	}
	return std::move(Output).str();
}

const char* Describe(GenerateError Code)
{
	using enum GenerateError;
	switch (Code)
	{
		case InvalidSettings:
			return "invalid bounds, cell size, tolerance, standing or crouch profile, or step limits";
		case InvalidExclusion:
			return "invalid forbidden box";
		case InvalidTriangle:
			return "nonfinite collision triangle";
		case InvalidMaterial:
			return "unknown or dynamic material in static collision";
		case MissingSeeds:
			return "at least one --seed is required";
		case InvalidSeed:
			return "seed has no clear supported layer within tolerance";
		case AmbiguousSeed:
			return "seed is equally close to multiple supported layers";
		case UnreachableRequired:
			return "required point is outside the seeded walk grid or has no unique layer";
		case NodeLimit:
			return "generated grid exceeds the native version 11 node limit";
	}
	return "unknown walk-grid generation error";
}
} // namespace Multiplayer::ArenaWalkGrid

