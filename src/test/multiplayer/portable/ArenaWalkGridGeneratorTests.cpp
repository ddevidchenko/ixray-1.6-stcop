#include "../../../utils/ArenaNavPack/WalkGridGenerator.h"

#include <algorithm>
#include <cstdio>
#include <limits>

namespace ArenaWalkGridGeneratorTests
{
using namespace Multiplayer::ArenaWalkGrid;
using Multiplayer::ArenaCollision::MaterialTable;
using Multiplayer::ArenaCollision::Triangle;

const MaterialTable Materials{{0, {0, false}}, {7, {1, false, true}}, {9, {1, false, true, true}}, {11, {0, true}}};
constexpr GenerateSettings Settings{{{-1, -1, -1}, {4, 6, 3}}, {.25f, 1.8f, 30.f}, 1.f, .2f};
constexpr Point Origin[]{{0, 0, 0}};
constexpr Point OtherEnd[]{{3, 0, 0}};

bool Expect(bool Passed, const char* What)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", What);
	}
	return Passed;
}

void Quad(std::vector<Triangle>& Scene, Point A, Point B, Point C, Point D, u16 Surface = 0)
{
	Scene.push_back({{A, B, C}, Surface});
	Scene.push_back({{A, C, D}, Surface});
}

void Floor(std::vector<Triangle>& Scene, f32 First, f32 Last, f32 Low, f32 High, u16 Surface = 0, f32 MinZ = -1.f, f32 MaxZ = 3.f)
{
	Quad(Scene, {First, Low, MinZ}, {First, Low, MaxZ}, {Last, High, MaxZ}, {Last, High, MinZ}, Surface);
}

void Wall(std::vector<Triangle>& Scene, f32 At, f32 MinZ, f32 MaxZ, u16 Surface)
{
	Quad(Scene, {At, 0, MinZ}, {At, 3, MinZ}, {At, 3, MaxZ}, {At, 0, MaxZ}, Surface);
}

bool CheckFlat()
{
	std::vector<Triangle> Scene;
	for (s32 X = -1; X < 4; ++X)
	{
		for (s32 Z = -1; Z < 3; ++Z)
		{
			Floor(Scene, f32(X), f32(X + 1), 0, 0, 0, f32(Z), f32(Z + 1));
		}
	}
	const auto Generated = Generate(Scene, Materials, Settings, Origin, OtherEnd);
	if (!Expect(Generated && Generated->size() == 12, "A seeded, stitched flat floor fills exactly the standing centers inside the arena."))
	{
		return false;
	}
	const auto Native = SerializedGrid::Write(*Generated, {11, 1, {}, {1, 0}});
	if (!Expect(Native.has_value(), "Generated nodes are directly usable by the native writer."))
	{
		return false;
	}
	const auto Grid = Grid::Read(Native->GetBytes());
	if (!Expect(Grid.has_value(), "The generated native grid reloads."))
	{
		return false;
	}
	const auto Center = Grid->Project({1, 0, 1}, .001f);
	const auto West = Grid->Project({0, 0, 1}, .001f), Forward = Grid->Project({1, 0, 2}, .001f);
	const auto East = Grid->Project({2, 0, 1}, .001f), Back = Grid->Project({1, 0, 0}, .001f);
	bool Passed = Expect(Center && West && Forward && East && Back && Grid->GetNodes()[*Center].Links == xr_array{*West, *Forward, *East, *Back}, "All four native directional slots refer to the correct neighboring columns.");
	const auto Text = SerializeGeneratedNodes(*Generated);
	Passed &= Expect(Text.starts_with("arena_baked_nodes 1 0 0 -\n") && Text.contains("126 0 0"), "The generated source carries native +Y planes and can be cover-baked as a fresh grid.");
	std::ranges::reverse(Scene);
	constexpr Point Repeated[]{{0, 0, 0}, {0, 0, 0}};
	const auto Reordered = Generate(Scene, Materials, Settings, Repeated);
	Passed &= Expect(Reordered && SerializeGeneratedNodes(*Reordered) == Text, "Triangle order and a repeated seed leave the same deterministic artifact.");
	return Passed;
}

bool CheckClearance()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	std::vector<Triangle> Ground;
	Floor(Ground, -1, 4, 0, 0);
	auto Scene = Ground;
	Wall(Scene, 1.5f, -1, -.16f, 0);
	Wall(Scene, 1.5f, .16f, 1, 0);
	auto Rejected = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	bool Passed = Expect(!Rejected && Rejected.error().Code == GenerateError::UnreachableRequired, "A narrow doorway blocks the swept standing profile despite clear centers on both sides.");
	Scene = Ground;
	Wall(Scene, 1.5f, -1, -.31f, 0);
	Wall(Scene, 1.5f, .31f, 1, 0);
	Passed &= Expect(Generate(Scene, Materials, Corridor, Origin, OtherEnd).has_value(), "A doorway wider than the standing profile connects the corridor.");
	Scene = Ground;
	Wall(Scene, 1.5f, -1, 1, 7);
	Passed &= Expect(Generate(Scene, Materials, Corridor, Origin, OtherEnd).has_value(), "Passable decoration does not block or support walking.");
	Wall(Scene, 1.5f, -1, 1, 9);
	Rejected = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	Passed &= Expect(!Rejected && Rejected.error().Code == GenerateError::UnreachableRequired, "An invisible actor obstacle still blocks traversal.");
	Scene = Ground;
	Floor(Scene, 1.4f, 1.6f, 1.3f, 1.3f);
	Rejected = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	Passed &= Expect(!Rejected && Rejected.error().Code == GenerateError::UnreachableRequired, "A low ceiling between clear node centers blocks the swept route.");
	Scene = Ground;
	Scene.push_back({{{{1.5f, .2f, 0}, {1.5f, 1.3f, 0}, {1.5f, 2.4f, 0}}}, 0});
	Passed &= Expect(Generate(Scene, Materials, Corridor, Origin, OtherEnd).has_value(), "A zero-area face cannot become an invisible wall.");
	Scene = Ground;
	Floor(Scene, -.3f, .3f, 1.3f, 1.3f);
	const auto BlockedSeed = Generate(Scene, Materials, Corridor, Origin);
	Passed &= Expect(!BlockedSeed && BlockedSeed.error().Code == GenerateError::InvalidSeed, "A ceiling at the seed prevents a standing node even when the floor is supported.");
	constexpr WorldBox Excluded[]{{{1.4f, -.1f, -1.f}, {1.6f, 2.f, 1.f}}};
	Rejected = Generate(Ground, Materials, Corridor, Origin, OtherEnd, Excluded);
	Passed &= Expect(!Rejected && Rejected.error().Code == GenerateError::UnreachableRequired, "A forbidden volume between centers blocks seed expansion.");
	return Passed;
}

bool CheckSupport()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	std::vector<Triangle> Scene;
	Floor(Scene, -1, 1.4f, 0, 0);
	Floor(Scene, 1.6f, 4, 0, 0);
	const auto Gap = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	bool Passed = Expect(!Gap && Gap.error().Code == GenerateError::UnreachableRequired, "The flood cannot bridge an unsupported gap between valid node footprints.");
	Scene.clear();
	Floor(Scene, -1, 4, 0, 0, 7);
	const auto Decoration = Generate(Scene, Materials, Corridor, Origin);
	Passed &= Expect(!Decoration && Decoration.error().Code == GenerateError::InvalidSeed, "Passable triangles are not supporting ground.");
	Scene.clear();
	Floor(Scene, -1, 4, 0, 0, 0, -.12f, .12f);
	const auto Beam = Generate(Scene, Materials, Corridor, Origin);
	Passed &= Expect(!Beam && Beam.error().Code == GenerateError::InvalidSeed, "A center hit on a narrow beam cannot support the standing footprint.");
	Scene.clear();
	Floor(Scene, -1, 4, -.25f, 1.f);
	constexpr Point RampEnd[]{{3, .75f, 0}};
	const auto Ramp = Generate(Scene, Materials, Corridor, Origin, RampEnd);
	Passed &= Expect(Ramp && Ramp->size() == 4 && (*Ramp)[0].Plane == (0x8000u | (25u << 7) | 100u), "A continuous shallow ramp produces sloped native planes and reachable layers across columns.");
	std::vector<Triangle> Ledge;
	Floor(Ledge, -1, 1.5f, 0, 0);
	Floor(Ledge, 1.5f, 4, .3f, .3f);
	constexpr Point Raised[]{{3, .3f, 0}};
	const auto Step = Generate(Ledge, Materials, Corridor, Origin, Raised);
	Passed &= Expect(!Step && Step.error().Code == GenerateError::UnreachableRequired, "A height discontinuity remains disconnected in the continuous-plane slice.");
	Floor(Ledge, -1, 4, 3, 3);
	auto Underside = std::vector<Triangle>(Ledge.end() - 2, Ledge.end());
	for (auto& Face : Underside)
	{
		std::swap(Face.Points[0], Face.Points[1]);
	}
	constexpr Point Under[]{{0, 3, 0}};
	const auto BackFace = Generate(Underside, Materials, Corridor, Under);
	Passed &= Expect(!BackFace && BackFace.error().Code == GenerateError::InvalidSeed, "Down-facing triangles cannot supply a floor even at seed height.");
	Corridor.Standing.MaxSlopeDegrees = 10;
	const auto Steep = Generate(Scene, Materials, Corridor, Origin);
	Passed &= Expect(!Steep && Steep.error().Code == GenerateError::InvalidSeed, "The explicit standing slope limit rejects a steep support plane.");
	return Passed;
}

std::vector<Triangle> TwoTreads(f32 Rise, f32 Gap = 0.f)
{
	std::vector<Triangle> Scene;
	Floor(Scene, -1, 1.5f - Gap * .5f, 0, 0);
	Floor(Scene, 1.5f + Gap * .5f, 4, Rise, Rise);
	if (Gap == 0.f)
	{
		Quad(Scene, {1.5f, 0, -1}, {1.5f, Rise, -1}, {1.5f, Rise, 1}, {1.5f, 0, 1});
	}
	return Scene;
}

bool CheckStepDirections()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	auto Scene = TwoTreads(.25f);
	constexpr Point Lower[]{{1, 0, 0}};
	constexpr Point Upper[]{{2, .25f, 0}};
	constexpr Point Both[]{Lower[0], Upper[0]};
	Corridor.Steps = {.25f, .125f};
	const auto Uphill = Generate(Scene, Materials, Corridor, Lower, Upper);
	bool Passed = Expect(Uphill && Uphill->size() == 4, "A welded riser at the allowed height connects both treads uphill.");
	const auto Downhill = Generate(Scene, Materials, Corridor, Upper, Lower);
	Passed &= Expect(!Downhill && Downhill.error().Code == GenerateError::UnreachableRequired, "The lower step-down limit refuses the reverse direction.");
	const auto Read = [&]() -> std::optional<Grid>
	{
		if (!Uphill)
		{
			return {};
		}
		const auto Native = SerializedGrid::Write(*Uphill, {11, 1, {}, {1, 0}});
		if (!Native)
		{
			return {};
		}
		auto Reloaded = Grid::Read(Native->GetBytes());
		return Reloaded ? std::optional(std::move(*Reloaded)) : std::nullopt;
	}();
	if (Expect(Read.has_value(), "The one-way stair can be written and reloaded as native adjacency."))
	{
		const auto From = Read->Project(Lower[0], .01f);
		const auto To = Read->Project(Upper[0], .01f);
		Passed &= Expect(From && To && Read->GetNodes()[*From].Links[2] == *To && Read->GetNodes()[*To].Links[0] == NoNode, "The +X uphill native slot survives sorting without inventing a -X return.");
	}
	else
	{
		Passed = false;
	}
	Corridor.Steps = {0, .25f};
	const auto Descent = Generate(Scene, Materials, Corridor, Upper, Lower);
	Passed &= Expect(Descent && Descent->size() == 4, "Downhill can be enabled independently at the exact drop limit.");
	const auto Ascent = Generate(Scene, Materials, Corridor, Lower, Upper);
	Passed &= Expect(!Ascent && Ascent.error().Code == GenerateError::UnreachableRequired, "A zero step-up limit disables that direction.");
	Corridor.Steps = {.25f, .25f};
	const auto TwoWay = Generate(Scene, Materials, Corridor, Both);
	Passed &= Expect(TwoWay && TwoWay->size() == 4 && (*TwoWay)[0].Links[2] == 1 && (*TwoWay)[1].Links[0] == 0, "Each direction is baked independently when both limits allow the step.");
	std::ranges::reverse(Scene);
	const auto Reordered = Generate(Scene, Materials, Corridor, Both);
	Passed &= Expect(Reordered && TwoWay && SerializeGeneratedNodes(*Reordered) == SerializeGeneratedNodes(*TwoWay), "Stepped links are deterministic when triangle ordering changes.");
	for (auto& Face : Scene)
	{
		for (auto& Vertex : Face.Points)
		{
			Vertex.X = 3.f - Vertex.X;
		}
		std::swap(Face.Points[0], Face.Points[1]);
	}
	constexpr Point MirroredLow[]{{2, 0, 0}};
	constexpr Point MirroredHigh[]{{1, .25f, 0}};
	const auto Mirrored = Generate(Scene, Materials, Corridor, MirroredLow, MirroredHigh);
	const u32 West = Mirrored && !Mirrored->empty() ? Mirrored->front().Links[0] : NoNode;
	Passed &= Expect(Mirrored && West < Mirrored->size() && (*Mirrored)[West].Position.Y == .25f, "Mirroring the stair reverses the rail's low and high ends and uses the -X native slot.");
	return Passed;
}

bool CheckStepSelection()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	Corridor.Steps = {.25f, .25f};
	std::vector<Triangle> Stairs;
	Floor(Stairs, -1, .5f, 0, 0);
	Floor(Stairs, .5f, 1.5f, .25f, .25f);
	Floor(Stairs, 1.5f, 4, .5f, .5f);
	constexpr Point Top[]{{3, .5f, 0}};
	const auto Chain = Generate(Stairs, Materials, Corridor, Origin, Top);
	bool Passed = Expect(Chain && Chain->size() == 4 && (*Chain)[0].Links[2] == 1 && (*Chain)[1].Links[2] == 2, "Each rise in a stair chain is checked between consecutive treads.");
	for (auto& Face : Stairs)
	{
		for (auto& Vertex : Face.Points)
		{
			std::swap(Vertex.X, Vertex.Z);
		}
		std::swap(Face.Points[0], Face.Points[1]);
	}
	std::swap(Corridor.Arena.Maximum.X, Corridor.Arena.Maximum.Z);
	constexpr Point ForwardTop[]{{0, .5f, 3}};
	const auto Forward = Generate(Stairs, Materials, Corridor, Origin, ForwardTop);
	Passed &= Expect(Forward && Forward->size() == 4 && (*Forward)[0].Links[1] == 1 && (*Forward)[1].Links[3] == 0, "The same stair along Z uses the forward and back native slots.");

	Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	Corridor.Standing.Height = .2f;
	Corridor.Steps = {.5f, .5f};
	std::vector<Triangle> Layers;
	Floor(Layers, -1, 1.5f, 1, 1);
	Floor(Layers, 1.5f, 4, .5f, .5f);
	Floor(Layers, 1.5f, 4, 1.5f, 1.5f);
	constexpr Point Middle[]{{1, 1, 0}};
	constexpr Point Branches[]{Middle[0], {2, .5f, 0}, {2, 1.5f, 0}};
	const auto Tied = Generate(Layers, Materials, Corridor, Branches);
	Passed &= Expect(Tied && Tied->size() == 6 && (*Tied)[0].Links[2] == NoNode, "Two equally close swept step targets leave the single native direction unset.");
	const auto Higher = Generate(Layers, Materials, Corridor, xr_span(Branches).last(1), Middle);
	const auto Lower = Generate(Layers, Materials, Corridor, xr_span(Branches).subspan(1, 1), Middle);
	Passed &= Expect(Higher && Lower, "Both competing branches have supported and clear sweeps.");
	auto Unequal = Layers;
	for (auto& Face : xr_span(Unequal).last(2))
	{
		for (auto& Vertex : Face.Points)
		{
			Vertex.Y = 1.25f;
		}
	}
	constexpr Point Shallow[]{{2, 1.25f, 0}};
	const auto Nearest = Generate(Unequal, Materials, Corridor, Middle, Shallow);
	Passed &= Expect(Nearest.has_value(), "Competing clear steps prefer the smaller height change.");
	Floor(Unequal, .9f, 1.1f, 1.3f, 1.3f);
	const auto Fallback = Generate(Unequal, Materials, Corridor, Middle, xr_span(Branches).subspan(1, 1));
	Passed &= Expect(Fallback.has_value(), "A blocked nearer step leaves the farther supported step eligible.");
	Floor(Layers, 1.5f, 4, 1, 1);
	constexpr Point Continue[]{{2, 1, 0}};
	const auto Coplanar = Generate(Layers, Materials, Corridor, Middle, Continue);
	const u32 East = Coplanar && !Coplanar->empty() ? Coplanar->front().Links[2] : NoNode;
	Passed &= Expect(Coplanar && East < Coplanar->size() && (*Coplanar)[East].Position.Y == 1, "A clear same-plane continuation has precedence over a step to another layer.");
	return Passed;
}

bool CheckStepClearance()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	Corridor.Steps = {.25f, .25f};
	constexpr Point Lower[]{{1, 0, 0}};
	constexpr Point Upper[]{{2, .25f, 0}};
	constexpr Point Both[]{Lower[0], Upper[0]};
	const auto DeniesCrossing = [&](xr_span<const Triangle> Scene, xr_span<const WorldBox> Excluded = {})
	{
		const auto Isolated = Generate(Scene, Materials, Corridor, Both, {}, Excluded);
		const auto Across = Generate(Scene, Materials, Corridor, Lower, Upper, Excluded);
		return Isolated && Isolated->size() == 4 && (*Isolated)[0].Links[2] == NoNode && (*Isolated)[1].Links[0] == NoNode &&
			   !Across && Across.error().Code == GenerateError::UnreachableRequired;
	};
	auto Scene = TwoTreads(.25f);
	Floor(Scene, .85f, 1.15f, 1.9f, 1.9f);
	bool Passed = Expect(DeniesCrossing(Scene), "A ceiling that clears both resting poses can block the lifted body.");
	Scene = TwoTreads(.25f);
	Wall(Scene, 1.5f, -.19f, .19f, 9);
	Passed &= Expect(DeniesCrossing(Scene), "The raised horizontal sweep still collides with invisible actor obstacles.");
	Scene = TwoTreads(.25f);
	constexpr WorldBox Excluded[]{{{1.4f, 1.9f, -.1f}, {1.6f, 2.2f, .1f}}};
	Passed &= Expect(DeniesCrossing(Scene, Excluded), "A forbidden volume intersecting only the step sweep blocks both directions.");
	Scene = TwoTreads(.25f, .12f);
	Passed &= Expect(DeniesCrossing(Scene), "A step cannot bridge a gap between valid lower and upper footprints.");
	Scene.clear();
	Floor(Scene, -1, 1.5f, 0, 0);
	Floor(Scene, 1.5f, 4, .25f, .25f, 0, -1, .1f);
	Floor(Scene, 1.56f, 4, .25f, .25f, 0, .1f, 1);
	Passed &= Expect(DeniesCrossing(Scene), "A seam that touches under the center still fails when a side rail crosses a gap.");

	// Deliberately separate the source and raised body volumes to test the vertical sweep in isolation.
	Corridor.Steps = {2.25f, 2.25f};
	constexpr Point TallUpper[]{{2, 2.25f, 0}};
	constexpr Point TallBoth[]{Lower[0], TallUpper[0]};
	Scene = TwoTreads(2.25f);
	const auto Clear = Generate(Scene, Materials, Corridor, Lower, TallUpper);
	Passed &= Expect(Clear.has_value(), "The test profile permits the clear vertical phase.");
	Floor(Scene, .9f, 1.1f, 2.f, 2.f);
	const auto Tall = Generate(Scene, Materials, Corridor, TallBoth);
	Passed &= Expect(Tall && Tall->size() == 4 && (*Tall)[0].Links[2] == NoNode && (*Tall)[1].Links[0] == NoNode, "An intervening obstruction in only the vertical phase blocks the lift and settle.");
	return Passed;
}

bool CheckLayersAndErrors()
{
	std::vector<Triangle> Scene;
	Floor(Scene, -1, 4, 0, 0);
	Floor(Scene, -1, 4, 3, 3);
	constexpr Point Both[]{{0, 0, 0}, {0, 3, 0}};
	const auto LowerOnly = Generate(Scene, Materials, Settings, Origin, xr_span(Both).last(1));
	bool Passed = Expect(!LowerOnly && LowerOnly.error().Code == GenerateError::UnreachableRequired && LowerOnly.error().Index == 0, "An unseeded stacked floor remains unreachable.");
	const auto Separate = Generate(Scene, Materials, Settings, Both);
	Passed &= Expect(Separate && Separate->size() == 24 && std::ranges::all_of(*Separate, [&](const BakedNode& Node)
																			   { return std::ranges::all_of(Node.Links, [&](u32 To)
																											{ return To == NoNode || (To < Separate->size() && (*Separate)[To].Position.Y == Node.Position.Y); }); }),
					 "Two seeds retain both stacked floors with no cross-layer walking edges.");
	auto WideTolerance = Settings;
	WideTolerance.HeightTolerance = 2;
	constexpr Point MidAir[]{{0, 1.5f, 0}};
	const auto Ambiguous = Generate(Scene, Materials, WideTolerance, MidAir);
	Passed &= Expect(!Ambiguous && Ambiguous.error().Code == GenerateError::AmbiguousSeed, "An equidistant seed does not silently select a story.");
	const auto Missing = Generate(Scene, Materials, Settings, {});
	Passed &= Expect(!Missing && Missing.error().Code == GenerateError::MissingSeeds, "A generator requires at least one seed.");
	auto Bad = Settings;
	Bad.CellSize = std::numeric_limits<f32>::denorm_min();
	const auto BadSize = Generate(Scene, Materials, Bad, Origin);
	Passed &= Expect(!BadSize && BadSize.error().Code == GenerateError::InvalidSettings, "An unrepresentable lattice is rejected before allocating columns.");
	for (const auto Invalid : {StepLimits{-.1f, 0}, StepLimits{0, std::numeric_limits<f32>::infinity()}})
	{
		Bad = Settings;
		Bad.Steps = Invalid;
		const auto BadStep = Generate(Scene, Materials, Bad, Origin);
		Passed &= Expect(!BadStep && BadStep.error().Code == GenerateError::InvalidSettings, "Step limits must be finite and nonnegative.");
	}
	for (const u16 Material : {u16(11), u16(14)})
	{
		Scene.back().MaterialId = Material;
		const auto BadMaterial = Generate(Scene, Materials, Settings, Origin);
		Passed &= Expect(!BadMaterial && BadMaterial.error().Code == GenerateError::InvalidMaterial && BadMaterial.error().MaterialId == Material, "Dynamic or missing material IDs in static CForm fail explicitly.");
	}
	return Passed;
}

bool Run()
{
	bool Passed = CheckFlat();
	Passed &= CheckClearance();
	Passed &= CheckSupport();
	Passed &= CheckStepDirections();
	Passed &= CheckStepSelection();
	Passed &= CheckStepClearance();
	Passed &= CheckLayersAndErrors();
	if (Passed)
	{
		std::puts("Arena walk grid generator checks passed");
	}
	return Passed;
}
} // namespace ArenaWalkGridGeneratorTests

