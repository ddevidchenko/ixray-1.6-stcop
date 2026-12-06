#include "WalkGridGenerator.h"
#include "WalkSurface.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <numeric>
#include <sstream>
#include <tuple>

namespace Multiplayer::ArenaWalkGrid
{
namespace
{
using namespace Surface;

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
	// Faces within this height above the ground touch it rather than rise above it.
	f64 Contact;
	// Height changes the feet may make while moving toward the next center.
	StepReach Moving;
	// Height changes the feet may make in either direction under a resting body.
	f64 Reach;

	// A body steps only onto faces it would touch, so it passes under anything at or above its head.
	static StepReach Within(StepReach Limits, BodyDimensions Body)
	{
		return {std::min(Limits.Up, f64(Body.Height)), Limits.Down};
	}
};

TraversalRules MakeRules(const GenerateSettings& Settings, xr_span<const WorldBox> Excluded)
{
	const f64 Contact = ContactTolerance + Settings.Roughness;
	const StepReach Moving{std::max<f64>(Settings.Steps.MaxUp, Contact), std::max<f64>(Settings.Steps.MaxDown, Contact)};
	return {Settings.Arena, Excluded, Contact, Moving, std::max(Moving.Up, Moving.Down)};
}

enum class Axis
{
	X,
	Z
};

Axis Across(Axis Along)
{
	return Along == Axis::X ? Axis::Z : Axis::X;
}

f64 Coordinate(Point At, Axis Along)
{
	return Along == Axis::X ? At.X : At.Z;
}

// A stretch of a rail in world coordinates along its axis, where the feet rest on one face.
struct Stretch
{
	f64 First, Last;
	const Face* Support;
};

// The feet under a body walking along one axis, traced on rails at its center line and both sides.
struct Stride
{
	Axis Along;
	// Perpendicular world coordinate of each rail.
	xr_array<f64, 3> Offsets;
	xr_array<std::vector<Stretch>, 3> Rails;
	// Feet height at the destination center.
	f64 Height;

	f64 HeightOf(const Stretch& Item, std::size_t Rail, f64 At) const
	{
		return Along == Axis::X ? Item.Support->Surface->Height(At, Offsets[Rail]) : Item.Support->Surface->Height(Offsets[Rail], At);
	}

	// The highest ground a rail walks over at a coordinate.
	std::optional<f64> HeightAt(std::size_t Rail, f64 At) const
	{
		std::optional<f64> Highest;
		for (const auto& Item : Rails[Rail])
		{
			if (Item.First - SeamTolerance <= At && At <= Item.Last + SeamTolerance)
			{
				Highest = std::max(Highest.value_or(-std::numeric_limits<f64>::infinity()), HeightOf(Item, Rail, At));
			}
		}
		return Highest;
	}
};

// Trace the feet between two coordinates on a rail along an axis and append the stretches walked.
std::optional<Feet> Segment(xr_span<const Face* const> Faces, Axis Along, f64 Across, f64 From, f64 To, Feet Start, StepReach Reach, std::vector<Stretch>& Walked)
{
	if (From == To)
	{
		return Start;
	}
	const Rail Path = Along == Axis::X ? Rail{From, Across, To, Across} : Rail{Across, From, Across, To};
	std::vector<Piece> Pieces;
	const auto End = TraceRail(Faces, Path, Start, Reach, Pieces);
	for (const auto& [First, Last, Support] : Pieces)
	{
		const f64 A = std::lerp(From, To, First), B = std::lerp(From, To, Last);
		Walked.push_back({std::min(A, B), std::max(A, B), Support});
	}
	return End;
}

// Height range of the part of a face inside a footprint, measured from a base plane.
std::optional<Interval> RelativeHeights(const Face& Item, const Footprint& Area, const Plane& Base)
{
	const auto [A, B, C] = Item.Geometry->Points;
	const Polygon Clipped = ClipFootprint({{{{A.X, A.Y, A.Z}, {B.X, B.Y, B.Z}, {C.X, C.Y, C.Z}}}, 3}, Area);
	if (!Clipped.Size)
	{
		return {};
	}
	Interval Range{std::numeric_limits<f64>::infinity(), -std::numeric_limits<f64>::infinity()};
	for (const Position Vertex : xr_span(Clipped.Points).first(Clipped.Size))
	{
		const f64 Relative = Vertex.Y - Base.Height(Vertex.X, Vertex.Z);
		Range.First = std::min(Range.First, Relative);
		Range.Last = std::max(Range.Last, Relative);
	}
	return Range;
}

// Whether a body fits over a base plane in an area whose ground spans the given heights.
// Faces the feet walk on are ground. Other faces count as ground up to Allow above the base
// and block the body above that, up to its height.
bool BodyFits(xr_span<const Face* const> Faces, xr_span<const Face* const> Ground, const Footprint& Area, const Plane& Base, const Interval& Span, f64 Allow, f64 BodyHeight, const TraversalRules& Rules)
{
	const auto& [Min, Max] = Rules.Arena;
	if (Area.MinX < Min.X || Area.MaxX > Max.X || Area.MinZ < Min.Z || Area.MaxZ > Max.Z || Span.First < Min.Y || Span.Last + BodyHeight > Max.Y)
	{
		return false;
	}
	for (const auto& Box : Rules.Excluded)
	{
		const Footprint Extent{Box.Minimum.X, Box.Maximum.X, Box.Minimum.Z, Box.Maximum.Z};
		if (Area.Overlaps(Extent) && Box.Minimum.Y <= Span.Last + BodyHeight && Box.Maximum.Y >= Span.First)
		{
			return false;
		}
	}
	const f64 Spread = Base.Spread(Area), Middle = Base.Height(Area);
	// A face that only touches the edge of the area does not enter the body.
	const Footprint Inside{Area.MinX + SeamTolerance, Area.MaxX - SeamTolerance, Area.MinZ + SeamTolerance, Area.MaxZ - SeamTolerance};
	return std::ranges::none_of(Faces, [&](const Face* Item)
								{
		if (std::ranges::binary_search(Ground, Item) || !Item->Area.Overlaps(Inside) || Item->MaxY <= Middle - Spread + Allow || Item->MinY > Middle + Spread + BodyHeight)
		{
			return false;
		}
		const auto Range = RelativeHeights(*Item, Inside, Base);
		return Range && Range->Last > Allow && Range->First <= BodyHeight; });
}

// Whether the body has room along the center rail of a stride. It rests on each walkable
// stretch, and lifts or settles to the highest ground nearby where the feet change height.
bool HasRoom(xr_span<const Face* const> Faces, xr_span<const Face* const> Ground, const Footprint& Area, const Stride& Walked, BodyDimensions Body, const TraversalRules& Rules)
{
	const bool AlongX = Walked.Along == Axis::X;
	const f64 Begin = AlongX ? Area.MinX : Area.MinZ, Finish = AlongX ? Area.MaxX : Area.MaxZ;
	const auto Slab = [&](f64 First, f64 Last)
	{
		return AlongX ? Footprint{First, Last, Area.MinZ, Area.MaxZ} : Footprint{Area.MinX, Area.MaxX, First, Last};
	};
	const auto& Center = Walked.Rails[1];
	std::vector<Interval> Lifts;
	for (std::size_t Index = 0; Index < Center.size(); ++Index)
	{
		const auto& Item = Center[Index];
		if (!Item.Support->Floor)
		{
			Lifts.push_back({Item.First, Item.Last});
			continue;
		}
		const auto Part = Slab(Item.First, Item.Last);
		const auto& Base = *Item.Support->Floor;
		const f64 Spread = Base.Spread(Part), Middle = Base.Height(Part);
		if (!BodyFits(Faces, Ground, Part, Base, {Middle - Spread, Middle + Spread}, Rules.Reach, Body.Height, Rules))
		{
			return false;
		}
		if (Index + 1 < Center.size() && std::abs(Walked.HeightOf(Item, 1, Item.Last) - Walked.HeightOf(Center[Index + 1], 1, Item.Last)) > ContactTolerance)
		{
			Lifts.push_back({Item.Last, Item.Last});
		}
	}
	for (const auto& [First, Last] : Lifts)
	{
		const f64 Low = std::max(Begin, First - Body.HalfWidth), High = std::min(Finish, Last + Body.HalfWidth);
		Interval Span{std::numeric_limits<f64>::infinity(), -std::numeric_limits<f64>::infinity()};
		for (std::size_t Rail = 0; Rail < Walked.Rails.size(); ++Rail)
		{
			for (const auto& Item : Walked.Rails[Rail])
			{
				if (Item.Last < Low || Item.First > High)
				{
					continue;
				}
				for (const f64 At : {std::max(Item.First, Low), std::min(Item.Last, High)})
				{
					const f64 Height = Walked.HeightOf(Item, Rail, At);
					Span.First = std::min(Span.First, Height);
					Span.Last = std::max(Span.Last, Height);
				}
			}
		}
		if (!BodyFits(Faces, Ground, Slab(Low, High), Plane{0.0, 0.0, Span.Last}, Span, Rules.Contact, Body.Height, Rules))
		{
			return false;
		}
	}
	return true;
}

// Walk a body from a resting center along one axis to a coordinate, or across its own footprint
// when the coordinate is the center's. Succeeds when every rail has ground within reach and the
// body has room throughout.
std::optional<Stride> Walk(xr_span<const Face* const> Faces, Point From, f64 Height, Axis Along, f64 To, BodyDimensions Body, const TraversalRules& Rules)
{
	const f64 Start = Coordinate(From, Along), Side = Coordinate(From, Across(Along)), HalfWidth = Body.HalfWidth;
	const f64 Direction = To < Start ? -1.0 : 1.0;
	const StepReach Either = TraversalRules::Within({Rules.Reach, Rules.Reach}, Body), Moving = TraversalRules::Within(Rules.Moving, Body);
	const Feet Rest{Height, Height};
	Stride Result{Along, {Side - HalfWidth, Side, Side + HalfWidth}, {}, Height};
	std::vector<const Face*> Ground;
	for (std::size_t Index = 0; Index < Result.Rails.size(); ++Index)
	{
		const f64 Offset = Result.Offsets[Index];
		auto& Walked = Result.Rails[Index];
		// Side rails start where the feet reach by stepping sideways from the center.
		std::vector<Stretch> Hop;
		const auto Beside = Segment(Faces, Across(Along), Start, Side, Offset, Rest, Either, Hop);
		if (!Beside || !Segment(Faces, Along, Offset, Start, Start - Direction * HalfWidth, *Beside, Either, Walked))
		{
			return {};
		}
		const auto Arrival = Segment(Faces, Along, Offset, Start, To, *Beside, Moving, Walked);
		if (!Arrival || !Segment(Faces, Along, Offset, To, To + Direction * HalfWidth, *Arrival, Either, Walked))
		{
			return {};
		}
		std::ranges::sort(Walked, {}, &Stretch::First);
		for (const auto* Stretches : {&Hop, &Walked})
		{
			for (const auto& Item : *Stretches)
			{
				if (Item.Support->Floor)
				{
					Ground.push_back(Item.Support);
				}
			}
		}
	}
	// The feet rest at the destination center on the highest face the center rail reaches there,
	// whichever side they arrive from.
	Result.Height = *Result.HeightAt(1, To);
	std::ranges::sort(Ground);
	Ground.erase(std::ranges::unique(Ground).begin(), Ground.end());
	const f64 First = std::min(Start, To) - HalfWidth, Last = std::max(Start, To) + HalfWidth;
	const Footprint Area = Along == Axis::X ? Footprint{First, Last, Side - HalfWidth, Side + HalfWidth} : Footprint{Side - HalfWidth, Side + HalfWidth, First, Last};
	if (!HasRoom(Faces, Ground, Area, Result, Body, Rules))
	{
		return {};
	}
	return Result;
}

// The native plane of a node: the plane of a face under the center when the ground across the
// footprint lies on it, otherwise a least-squares plane through nine samples of that ground.
Plane FitGround(const Stride& Walked, f64 Center, xr_span<const Plane> Faces)
{
	struct Sample
	{
		f64 X, Z, Y;
	};
	const f64 HalfWidth = Walked.Offsets[1] - Walked.Offsets[0];
	xr_array<Sample, 9> Samples;
	std::size_t Count = 0;
	for (std::size_t Rail = 0; Rail < Walked.Rails.size(); ++Rail)
	{
		for (const f64 At : {Center - HalfWidth, Center, Center + HalfWidth})
		{
			const f64 Y = Walked.HeightAt(Rail, At).value_or(Faces.front().Height(At, Walked.Offsets[Rail]));
			Samples[Count++] = Walked.Along == Axis::X ? Sample{At, Walked.Offsets[Rail], Y} : Sample{Walked.Offsets[Rail], At, Y};
		}
	}
	for (const auto& Candidate : Faces)
	{
		if (std::ranges::all_of(Samples, [&](const Sample& Item)
								{ return std::abs(Item.Y - Candidate.Height(Item.X, Item.Z)) <= ContactTolerance; }))
		{
			return Candidate;
		}
	}
	// The samples form a symmetric grid, so the least-squares slopes separate by axis.
	const f64 CenterX = Samples[4].X, CenterZ = Samples[4].Z;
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
	// The feet height at the center, before rounding to the native float position.
	f64 Height;
	Plane Floor;
	bool Standing = false;
	bool Crouching = false;
	u32 Node = NoNode;

	bool Supports(Stance Pose) const
	{
		return Pose == Stance::Standing ? Standing : Crouching;
	}
};

struct Location
{
	Cell Column;
	std::size_t Index;
};

class SeedFlood
{
public:
	SeedFlood(const CollisionMesh& Mesh, const GenerateSettings& Settings, xr_span<const WorldBox> Excluded, Cell Last)
		: Mesh(Mesh), Settings(Settings), Rules(MakeRules(Settings, Excluded)), Last(Last) {}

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
					const auto Match = FindNeighbor(Origin, Nearby, Dx ? Axis::X : Axis::Z, Pose);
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

	BodyDimensions BodyOf(Stance Pose) const
	{
		return Pose == Stance::Standing ? BodyDimensions{Settings.Standing.HalfWidth, Settings.Standing.Height} : *Settings.Crouching;
	}

	// The neighbor layer the feet reach at the next center, when the body can walk there.
	std::optional<std::size_t> FindNeighbor(const Layer& Origin, xr_span<const Layer> Nearby, Axis Along, Stance Pose) const
	{
		if (Nearby.empty())
		{
			return {};
		}
		const auto Body = BodyOf(Pose);
		const auto& Target = Nearby.front().Center;
		const auto Faces = Mesh.Query(Sweep(Origin.Center, Target, Body.HalfWidth));
		const auto Walked = Walk(Faces, Origin.Center, Origin.Height, Along, Coordinate(Target, Along), Body, Rules);
		if (!Walked)
		{
			return {};
		}
		const auto Match = std::ranges::find_if(Nearby, [&](const Layer& Option)
												{ return Option.Supports(Pose) && std::abs(Option.Height - Walked->Height) <= ContactTolerance; });
		return Match == Nearby.end() ? std::nullopt : std::optional(std::size_t(Match - Nearby.begin()));
	}

	// A resting body fits when it can walk across its own footprint along both axes and the feet
	// stay at the layer height over the center rather than step onto a higher face there.
	std::optional<Stride> Rest(xr_span<const Face* const> Faces, const Layer& At, Stance Pose) const
	{
		const auto Body = BodyOf(Pose);
		auto Along = Walk(Faces, At.Center, At.Height, Axis::X, At.Center.X, Body, Rules);
		if (!Along || std::abs(Along->Height - At.Height) > ContactTolerance || !Walk(Faces, At.Center, At.Height, Axis::Z, At.Center.Z, Body, Rules))
		{
			return {};
		}
		return Along;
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
		// The narrower crouching footprint reuses the faces from the standing query.
		const auto Faces = Mesh.Query(Sweep({X, 0.f, Z}, {X, 0.f, Z}, Settings.Standing.HalfWidth));
		std::vector<Plane> Candidates;
		for (const auto* Face : Faces)
		{
			if (Face->Floor && ProjectRail(*Face->Geometry, X, Z, X, Z))
			{
				const f64 Y = Face->Floor->Height(X, Z);
				if (Y >= Min.Y && Y <= Settings.Arena.Maximum.Y)
				{
					Candidates.push_back(*Face->Floor);
				}
			}
		}
		std::ranges::sort(Candidates, {}, [&](const Plane& Floor)
						  { return std::tuple(Floor.Height(X, Z), Floor.SlopeX, Floor.SlopeZ, Floor.Offset); });
		for (std::size_t Index = 0; Index < Candidates.size();)
		{
			// Walkable faces meeting at the same height under the center form one layer.
			const f64 Y = Candidates[Index].Height(X, Z);
			const std::size_t First = Index;
			while (Index < Candidates.size() && Candidates[Index].Height(X, Z) - Y <= ContactTolerance)
			{
				++Index;
			}
			Layer Candidate{{X, f32(Y), Z}, Y, Candidates[First]};
			const auto Standing = Rest(Faces, Candidate, Stance::Standing);
			const auto Crouching = Settings.Crouching ? Rest(Faces, Candidate, Stance::Crouching) : std::nullopt;
			if (!Standing && !Crouching)
			{
				continue;
			}
			Candidate.Standing = Standing.has_value();
			Candidate.Crouching = Crouching.has_value();
			Candidate.Floor = FitGround(Standing ? *Standing : *Crouching, X, xr_span(Candidates).subspan(First, Index - First));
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

