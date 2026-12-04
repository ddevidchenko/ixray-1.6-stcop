#include "CoverBake.h"

#include <algorithm>
#include <limits>

namespace Multiplayer::ArenaCover
{
namespace
{
using ArenaCollision::Point;
using ArenaWalkGrid::CoverWords;
using Vector = xr_array<f64, 3>;

constexpr f32 HighHeight = 1.5f;
constexpr f32 LowHeight = 0.6f;
constexpr f64 MaxDistance = 30.0;
constexpr f64 OriginTolerance = 0.001;
constexpr f64 CoincidentTolerance = 0.00001;
constexpr std::size_t NoIndex = std::numeric_limits<std::size_t>::max();

Vector AsVector(Point P)
{
	return {P.X, P.Y, P.Z};
}

Vector Subtract(const Vector& Left, const Vector& Right)
{
	return {Left[0] - Right[0], Left[1] - Right[1], Left[2] - Right[2]};
}

Vector Cross(const Vector& Left, const Vector& Right)
{
	return {Left[1] * Right[2] - Left[2] * Right[1], Left[2] * Right[0] - Left[0] * Right[2], Left[0] * Right[1] - Left[1] * Right[0]};
}

f64 Dot(const Vector& Left, const Vector& Right)
{
	return Left[0] * Right[0] + Left[1] * Right[1] + Left[2] * Right[2];
}

struct Direction
{
	Vector Step;
	Vector Inverse;
	u32 XSlot;
	u32 ZSlot;
};

constexpr auto MakeDirections()
{
	// Eight octants, with two centered samples per octant. The native
	// left/forward/right/back words each summarize one horizontal half-plane.
	constexpr f64 Cos11 = 0.9807852804032304, Sin11 = 0.1950903220161283;
	constexpr f64 Cos33 = 0.8314696123025452, Sin33 = 0.5555702330196022;
	constexpr xr_array<xr_array<f64, 2>, 4> Quadrant{{{Cos11, Sin11}, {Cos33, Sin33}, {Sin33, Cos33}, {Sin11, Cos11}}};
	xr_array<Direction, 16> Result{};
	std::size_t Index = 0;
	for (const f64 XSign : {-1.0, 1.0})
	{
		for (const f64 ZSign : {-1.0, 1.0})
		{
			for (const auto& [Cos, Sin] : Quadrant)
			{
				const f64 X = XSign * Cos;
				const f64 Z = ZSign * Sin;
				Result[Index++] = {{X, 0.0, Z}, {1.0 / X, 0.0, 1.0 / Z}, XSign < 0.0 ? 0u : 2u, ZSign > 0.0 ? 1u : 3u};
			}
		}
	}
	return Result;
}

constexpr auto Directions = MakeDirections();

struct Bounds
{
	Vector Minimum;
	Vector Maximum;

	void Add(const Bounds& Other)
	{
		for (u32 Axis = 0; Axis < Minimum.size(); ++Axis)
		{
			Minimum[Axis] = std::min(Minimum[Axis], Other.Minimum[Axis]);
			Maximum[Axis] = std::max(Maximum[Axis], Other.Maximum[Axis]);
		}
	}

	bool Intersects(const Vector& Origin, const Direction& Ray) const
	{
		if (Origin[1] < Minimum[1] || Origin[1] > Maximum[1])
		{
			return false;
		}
		f64 Near = OriginTolerance;
		f64 Far = MaxDistance;
		for (u32 Axis : {0u, 2u})
		{
			const f64 A = (Minimum[Axis] - Origin[Axis]) * Ray.Inverse[Axis];
			const f64 B = (Maximum[Axis] - Origin[Axis]) * Ray.Inverse[Axis];
			Near = std::max(Near, std::min(A, B));
			Far = std::min(Far, std::max(A, B));
		}
		return Near <= Far;
	}
};

struct Face
{
	Vector Origin;
	Vector Edge1;
	Vector Edge2;
	Bounds Box;
	f32 Visibility;

	std::optional<f64> HitDistance(const Vector& Start, const Direction& Ray) const
	{
		// Double-sided segment/triangle test. The tolerance only covers shared triangle edges.
		constexpr f64 EdgeTolerance = 1e-9;
		const Vector Perp = Cross(Ray.Step, Edge2);
		const f64 Determinant = Dot(Edge1, Perp);
		if (Determinant == 0.0)
		{
			return {};
		}
		const Vector Offset = Subtract(Start, Origin);
		const f64 U = Dot(Offset, Perp) / Determinant;
		if (U < -EdgeTolerance || U > 1.0 + EdgeTolerance)
		{
			return {};
		}
		const Vector CrossOffset = Cross(Offset, Edge1);
		const f64 V = Dot(Ray.Step, CrossOffset) / Determinant;
		if (V < -EdgeTolerance || U + V > 1.0 + EdgeTolerance)
		{
			return {};
		}
		const f64 Distance = Dot(Edge2, CrossOffset) / Determinant;
		if (Distance > OriginTolerance && Distance <= MaxDistance)
		{
			return Distance;
		}
		return {};
	}
};

struct Hit
{
	f64 Distance;
	f32 Visibility;
};

struct Branch
{
	Bounds Box;
	std::size_t First;
	std::size_t End;
	std::size_t Left = NoIndex;
	std::size_t Right = NoIndex;
};

class CollisionScene
{
public:
	explicit CollisionScene(std::vector<Face> Geometry) : Faces(std::move(Geometry))
	{
		if (!Faces.empty())
		{
			Partition(0, Faces.size());
		}
	}

	CoverWords Sample(Point Position) const
	{
		std::vector<Hit> Hits;
		auto Origin = AsVector(Position);
		Origin[1] += HighHeight;
		const u16 High = SampleBand(Origin, Hits);
		Origin[1] = f64(Position.Y) + LowHeight;
		return {High, SampleBand(Origin, Hits)};
	}

private:
	std::vector<Face> Faces;
	std::vector<Branch> Branches;

	std::size_t Partition(std::size_t First, std::size_t End)
	{
		auto Box = Faces[First].Box;
		for (auto Index = First + 1; Index < End; ++Index)
		{
			Box.Add(Faces[Index].Box);
		}
		const auto Index = Branches.size();
		Branches.push_back({Box, First, End});
		constexpr std::size_t MaxLeafFaces = 8;
		if (End - First > MaxLeafFaces)
		{
			const auto Extent = Subtract(Box.Maximum, Box.Minimum);
			const auto Axis = std::size_t(std::ranges::max_element(Extent) - Extent.begin());
			const auto Middle = First + (End - First) / 2;
			std::ranges::nth_element(Faces.begin() + First, Faces.begin() + Middle, Faces.begin() + End, {}, [Axis](const Face& Item)
									 { return Item.Box.Minimum[Axis] + Item.Box.Maximum[Axis]; });
			const auto Left = Partition(First, Middle);
			const auto Right = Partition(Middle, End);
			Branches[Index].Left = Left;
			Branches[Index].Right = Right;
		}
		return Index;
	}

	// An opaque hit makes the rest of the ray irrelevant.
	bool CollectTranslucentHits(std::size_t Index, const Vector& Origin, const Direction& Ray, std::vector<Hit>& Hits) const
	{
		const auto& Branch = Branches[Index];
		if (!Branch.Box.Intersects(Origin, Ray))
		{
			return true;
		}
		if (Branch.Left != NoIndex)
		{
			return CollectTranslucentHits(Branch.Left, Origin, Ray, Hits) && CollectTranslucentHits(Branch.Right, Origin, Ray, Hits);
		}
		for (auto FaceIndex = Branch.First; FaceIndex < Branch.End; ++FaceIndex)
		{
			const auto& Face = Faces[FaceIndex];
			if (const auto Distance = Face.HitDistance(Origin, Ray))
			{
				if (Face.Visibility == 0.f)
				{
					return false;
				}
				Hits.push_back({*Distance, Face.Visibility});
			}
		}
		return true;
	}

	f64 RayVisibility(const Vector& Origin, const Direction& Ray, std::vector<Hit>& Hits) const
	{
		Hits.clear();
		if (!CollectTranslucentHits(0, Origin, Ray, Hits))
		{
			return 0.0;
		}
		std::ranges::sort(Hits, {}, &Hit::Distance);
		f64 Visibility = 1.0;
		for (std::size_t Index = 0; Index < Hits.size();)
		{
			const auto First = Hits[Index++];
			f32 Surface = First.Visibility;
			// A tessellated or duplicated surface attenuates once at the crossing.
			while (Index < Hits.size() && Hits[Index].Distance - First.Distance <= CoincidentTolerance)
			{
				Surface = std::min(Surface, Hits[Index++].Visibility);
			}
			Visibility *= Surface;
		}
		return Visibility;
	}

	u16 SampleBand(const Vector& Origin, std::vector<Hit>& Hits) const
	{
		if (Faces.empty())
		{
			return 0xffff;
		}
		xr_array<f64, 4> Exposure{};
		for (const auto& Ray : Directions)
		{
			const auto Visibility = RayVisibility(Origin, Ray, Hits);
			Exposure[Ray.XSlot] += Visibility;
			Exposure[Ray.ZSlot] += Visibility;
		}
		constexpr auto RaysPerHalfPlane = Directions.size() / 2;
		u16 Word = 0;
		for (u32 Slot = 0; Slot < Exposure.size(); ++Slot)
		{
			const u32 Level = u32(Exposure[Slot] * (15.0 / RaysPerHalfPlane) + 0.5);
			Word |= u16(Level << (Slot * 4));
		}
		return Word;
	}
};
} // namespace

std::expected<ArenaWalkGrid::CoverSampler, Issue> Build(xr_span<const ArenaCollision::Triangle> Triangles, const ArenaCollision::MaterialTable& Materials)
{
	std::vector<Face> Geometry;
	Geometry.reserve(Triangles.size());
	for (std::size_t Index = 0; Index < Triangles.size(); ++Index)
	{
		const auto& [Points, MaterialId] = Triangles[Index];
		if (!std::ranges::all_of(Points, ArenaLadders::Finite))
		{
			return std::unexpected(Issue{Error::InvalidTriangle, Index});
		}
		const auto Material = Materials.find(MaterialId);
		if (Material == Materials.end() || Material->second.Dynamic ||
			!(Material->second.Visibility >= 0.f && Material->second.Visibility <= 1.f))
		{
			return std::unexpected(Issue{Error::InvalidMaterial, Index, MaterialId});
		}
		const f32 Visibility = Material->second.Visibility;
		if (Visibility == 1.f)
		{
			continue;
		}
		const auto A = AsVector(Points[0]), B = AsVector(Points[1]), C = AsVector(Points[2]);
		Bounds Box{A, A};
		Box.Add({B, B});
		Box.Add({C, C});
		Geometry.push_back({A, Subtract(B, A), Subtract(C, A), Box, Visibility});
	}
	return ArenaWalkGrid::CoverSampler([Scene = CollisionScene(std::move(Geometry))](Point Position)
									   { return Scene.Sample(Position); });
}

const char* Describe(Error Code)
{
	switch (Code)
	{
		case Error::InvalidTriangle:
			return "nonfinite triangle";
		case Error::InvalidMaterial:
			return "unknown, dynamic or invalid game material for static cover";
	}
	return "unknown cover bake error";
}
} // namespace Multiplayer::ArenaCover

