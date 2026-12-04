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

std::optional<Plane> FindFloor(Point Origin, Position Normal, f64 MaxSlope)
{
	if (Normal.Y <= 0.0)
	{
		return {};
	}
	const f64 SlopeX = -Normal.X / Normal.Y, SlopeZ = -Normal.Z / Normal.Y;
	if (std::hypot(SlopeX, SlopeZ) > MaxSlope)
	{
		return {};
	}
	return Plane{SlopeX, SlopeZ, Origin.Y - SlopeX * Origin.X - SlopeZ * Origin.Z};
}

struct Face
{
	const Triangle* Geometry;
	Footprint Area;
	f64 MinY, MaxY;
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
		const f64 MaxSlope = std::tan(f64(Settings.Standing.MaxSlopeDegrees) * std::numbers::pi_v<f64> / 180.0);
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
				Mesh.Faces.push_back({&Surface, Area, MinY, MaxY, Material->second.ActorObstacle ? std::nullopt : FindFloor(A, Normal, MaxSlope)});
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

struct Polygon
{
	xr_array<Position, 12> Points;
	std::size_t Size;
};

Polygon Clip(Polygon Input, bool AxisX, f64 Limit, bool KeepAbove)
{
	Polygon Output{{}, 0};
	if (!Input.Size)
	{
		return Output;
	}
	const auto Distance = [&](Position Value)
	{
		const f64 Offset = (AxisX ? Value.X : Value.Z) - Limit;
		return KeepAbove ? Offset : -Offset;
	};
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

bool Obstructs(const Face& Item, const Footprint& Area, const Plane& Floor, f64 Height, f64 BaseLow, f64 BaseHigh)
{
	if (!Item.Area.Overlaps(Area) || Item.MaxY <= BaseLow + ContactTolerance || Item.MinY > BaseHigh + Height)
	{
		return false;
	}
	const auto [A, B, C] = Item.Geometry->Points;
	Polygon Clipped{{{{A.X, A.Y, A.Z}, {B.X, B.Y, B.Z}, {C.X, C.Y, C.Z}}}, 3};
	Clipped = Clip(Clipped, true, Area.MinX, true);
	Clipped = Clip(Clipped, true, Area.MaxX, false);
	Clipped = Clip(Clipped, false, Area.MinZ, true);
	Clipped = Clip(Clipped, false, Area.MaxZ, false);
	f64 Lowest = std::numeric_limits<f64>::infinity(), Highest = -Lowest;
	for (const Position Vertex : xr_span(Clipped.Points).first(Clipped.Size))
	{
		const f64 Relative = Vertex.Y - Floor.Height(Vertex.X, Vertex.Z);
		Lowest = std::min(Lowest, Relative);
		Highest = std::max(Highest, Relative);
	}
	return Highest > ContactTolerance && Lowest <= Height;
}

struct Interval
{
	f64 First, Last;
};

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

bool SweepClear(const Footprint& Area, const Plane& Base, f64 BodyHeight, xr_span<const Face* const> Faces, const WorldBox& Arena, xr_span<const WorldBox> Excluded)
{
	const auto& [Min, Max] = Arena;
	const f64 Spread = Base.Spread(Area), Height = Base.Height(Area);
	const f64 BaseLow = Height - Spread, BaseHigh = Height + Spread;
	const f64 Top = BaseHigh + BodyHeight;
	if (Area.MinX < Min.X || Area.MaxX > Max.X || Area.MinZ < Min.Z || Area.MaxZ > Max.Z || BaseLow < Min.Y || Top > Max.Y)
	{
		return false;
	}
	for (const auto& Box : Excluded)
	{
		if (Box.Minimum.Y <= Top && Box.Maximum.Y >= BaseLow &&
			Area.Overlaps({Box.Minimum.X, Box.Maximum.X, Box.Minimum.Z, Box.Maximum.Z}))
		{
			return false;
		}
	}
	return std::ranges::none_of(Faces, [&](const Face* Face)
								{ return Obstructs(*Face, Area, Base, BodyHeight, BaseLow, BaseHigh); });
}

std::vector<const Face*> SupportingFaces(const Footprint& Area, const Plane& Floor, xr_span<const Face* const> Faces)
{
	std::vector<const Face*> Supports;
	for (const auto* Face : Faces)
	{
		if (Face->Floor && Floor.Matches(*Face->Floor, Area))
		{
			Supports.push_back(Face);
		}
	}
	return Supports;
}

bool CanStand(const Footprint& Area, const Plane& Floor, SweepAxis Axis, xr_span<const Face* const> Faces, const GenerateSettings& Settings, xr_span<const WorldBox> Excluded)
{
	if (!SweepClear(Area, Floor, Settings.Standing.Height, Faces, Settings.Arena, Excluded))
	{
		return false;
	}
	const auto Supports = SupportingFaces(Area, Floor, Faces);
	return CheckRails(Area, Axis, [&](const Rail& Path)
					  { return LeadingSupport(Supports, Path) >= 1.0 - SeamTolerance; });
}

using Cell = std::pair<u32, u32>;

std::optional<Cell> LastCell(const GenerateSettings& Settings)
{
	const auto& [Min, Max] = Settings.Arena;
	const auto& Profile = Settings.Standing;
	if (!ValidBox(Settings.Arena) || !std::isfinite(Settings.CellSize) || Settings.CellSize <= 0.f ||
		!(std::isfinite(Profile.HalfWidth) && Profile.HalfWidth > 0.f && std::isfinite(Profile.Height) && Profile.Height > 0.f) ||
		!(Profile.MaxSlopeDegrees >= 0.f && Profile.MaxSlopeDegrees < 90.f) ||
		!std::isfinite(Settings.Steps.MaxUp) || Settings.Steps.MaxUp < 0.f ||
		!std::isfinite(Settings.Steps.MaxDown) || Settings.Steps.MaxDown < 0.f ||
		!std::isfinite(Settings.HeightTolerance) || Settings.HeightTolerance < 0.f)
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

struct Layer
{
	Point Center;
	Plane Floor;
	u32 Node = NoNode;
};

bool CanStep(const Layer& First, const Layer& Last, const Footprint& Area, SweepAxis Axis, xr_span<const Face* const> Faces, const GenerateSettings& Settings, xr_span<const WorldBox> Excluded)
{
	const bool Up = First.Center.Y < Last.Center.Y;
	const auto& Lower = Up ? First : Last;
	const auto& Upper = Up ? Last : First;
	const f64 Rise = Upper.Floor.Offset - Lower.Floor.Offset;
	const f64 BodyHeight = Settings.Standing.Height;
	const auto LowerFootprint = Sweep(Lower.Center, Lower.Center, Settings.Standing.HalfWidth);
	// A lift (or settle) occupies the whole vertical column at the lower tread.
	// The horizontal part moves at upper tread height and can touch the riser at the feet.
	if (!SweepClear(LowerFootprint, Lower.Floor, BodyHeight + Rise, Faces, Settings.Arena, Excluded) ||
		!SweepClear(Area, Upper.Floor, BodyHeight, Faces, Settings.Arena, Excluded))
	{
		return false;
	}
	const auto LowSupports = SupportingFaces(Area, Lower.Floor, Faces);
	const auto HighSupports = SupportingFaces(Area, Upper.Floor, Faces);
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
		: Mesh(Mesh), Settings(Settings), Excluded(Excluded), Last(Last) {}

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
				const auto Match = FindNeighbor(Origin, Layers(Next), Dx ? SweepAxis::X : SweepAxis::Z);
				if (!Match)
				{
					continue;
				}
				const u32 Node = Visit({Next, *Match});
				if (Node == NoNode)
				{
					return std::unexpected(GenerateIssue{GenerateError::NodeLimit});
				}
				Nodes[Origin.Node].Links[Slot] = Node;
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
	xr_span<const WorldBox> Excluded;
	Cell Last;
	std::map<Cell, std::vector<Layer>> Columns;
	std::vector<Location> Pending;
	std::vector<BakedNode> Nodes;

	std::optional<std::size_t> FindNeighbor(const Layer& Origin, xr_span<const Layer> Nearby, SweepAxis Axis) const
	{
		if (Nearby.empty())
		{
			return {};
		}
		const auto Area = Sweep(Origin.Center, Nearby.front().Center, Settings.Standing.HalfWidth);
		const auto Match = std::ranges::find_if(Nearby, [&](const Layer& Option)
												{ return Origin.Floor.Matches(Option.Floor, Area); });
		const bool StepsEnabled = Origin.Floor.IsFlat() && (Settings.Steps.MaxUp > 0.f || Settings.Steps.MaxDown > 0.f);
		if (Match == Nearby.end() && !StepsEnabled)
		{
			return {};
		}
		const auto Faces = Mesh.Query(Area);
		if (Match != Nearby.end() && CanStand(Area, Origin.Floor, Axis, Faces, Settings, Excluded))
		{
			return std::size_t(Match - Nearby.begin());
		}
		if (!StepsEnabled)
		{
			return {};
		}

		// Native adjacency has one slot per direction. Prefer the least height change
		// among clear steps and leave a tie unresolved.
		std::optional<std::size_t> Best;
		f64 BestRise = std::numeric_limits<f64>::infinity();
		bool Tied = false;
		for (std::size_t Index = 0; Index < Nearby.size(); ++Index)
		{
			const auto& Target = Nearby[Index];
			if (!Target.Floor.IsFlat())
			{
				continue;
			}
			const f64 Delta = Target.Floor.Offset - Origin.Floor.Offset;
			const f64 Rise = std::abs(Delta);
			const f64 Limit = Delta > 0.0 ? Settings.Steps.MaxUp : Settings.Steps.MaxDown;
			if (Rise <= ContactTolerance || Rise > Limit || Rise > BestRise + ContactTolerance ||
				!CanStep(Origin, Target, Area, Axis, Faces, Settings, Excluded))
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
		const Footprint Area = Sweep({X, 0.f, Z}, {X, 0.f, Z}, Settings.Standing.HalfWidth);
		const auto Faces = Mesh.Query(Area);
		std::vector<Layer> Candidates;
		for (const auto* Face : Faces)
		{
			if (Face->Floor && ProjectRail(*Face->Geometry, X, Z, X, Z))
			{
				const auto& Floor = *Face->Floor;
				const f64 Y = Floor.Height(X, Z);
				if (Y >= Min.Y && Y <= Settings.Arena.Maximum.Y)
				{
					Candidates.push_back({{X, f32(Y), Z}, Floor});
				}
			}
		}
		std::ranges::sort(Candidates, {}, [](const Layer& Candidate)
						  { return std::tuple(Candidate.Center.Y, Candidate.Floor.SlopeX, Candidate.Floor.SlopeZ, Candidate.Floor.Offset); });
		for (const auto& Candidate : Candidates)
		{
			if ((Result.empty() || !Result.back().Floor.Matches(Candidate.Floor, Area)) &&
				CanStand(Area, Candidate.Floor, SweepAxis::Both, Faces, Settings, Excluded))
			{
				Result.push_back(Candidate);
			}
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

std::string SerializeGeneratedNodes(xr_span<const BakedNode> Nodes)
{
	std::ostringstream Output;
	Output.imbue(std::locale::classic());
	Output << std::setprecision(std::numeric_limits<f32>::max_digits10) << "arena_baked_nodes 1 0 0 -\n";
	for (const auto& Node : Nodes)
	{
		const auto [X, Y, Z] = Node.Position;
		Output << X << ' ' << Y << ' ' << Z << ' ' << Node.Plane << " 0 0";
		for (u32 Link : Node.Links)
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
			return "invalid bounds, cell size, tolerance, standing profile or step limits";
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

