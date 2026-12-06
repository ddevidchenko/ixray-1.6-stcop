#include "WalkSurface.h"

#include <algorithm>
#include <limits>
#include <numbers>

namespace Multiplayer::ArenaWalkGrid::Surface
{
namespace
{
constexpr std::size_t NoBranch = std::numeric_limits<std::size_t>::max();

Position FaceNormal(const Triangle& Face)
{
	const auto [A, B, C] = Face.Points;
	const Position U{f64(B.X) - A.X, f64(B.Y) - A.Y, f64(B.Z) - A.Z};
	const Position V{f64(C.X) - A.X, f64(C.Y) - A.Y, f64(C.Z) - A.Z};
	return {U.Y * V.Z - U.Z * V.Y, U.Z * V.X - U.X * V.Z, U.X * V.Y - U.Y * V.X};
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
} // namespace

u16 Plane::Pack() const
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

f64 SlopeLimit(const StandingProfile& Profile)
{
	return std::tan(f64(Profile.MaxSlopeDegrees) * std::numbers::pi_v<f64> / 180.0);
}

std::expected<CollisionMesh, GenerateIssue> CollisionMesh::Build(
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

std::vector<const Face*> CollisionMesh::Query(const Footprint& Area) const
{
	std::vector<const Face*> Hits;
	if (!Branches.empty())
	{
		Query(0, Area, Hits);
	}
	return Hits;
}

std::size_t CollisionMesh::Partition(std::size_t First, std::size_t End)
{
	auto Area = Faces[First].Area;
	for (auto Index = First + 1; Index < End; ++Index)
	{
		Area.Add(Faces[Index].Area);
	}
	const auto Index = Branches.size();
	Branches.push_back({Area, First, End, NoBranch, NoBranch});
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

void CollisionMesh::Query(std::size_t Index, const Footprint& Area, std::vector<const Face*>& Hits) const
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

Footprint Sweep(Point First, Point Last, f64 HalfWidth)
{
	return {std::min(First.X, Last.X) - HalfWidth, std::max(First.X, Last.X) + HalfWidth, std::min(First.Z, Last.Z) - HalfWidth, std::max(First.Z, Last.Z) + HalfWidth};
}
} // namespace Multiplayer::ArenaWalkGrid::Surface
