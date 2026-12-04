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
	Passed &= CheckLayersAndErrors();
	if (Passed)
	{
		std::puts("Arena walk grid generator checks passed");
	}
	return Passed;
}
} // namespace ArenaWalkGridGeneratorTests

