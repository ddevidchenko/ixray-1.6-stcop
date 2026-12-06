#include "../../../utils/ArenaNavPack/WalkGridGenerator.h"

#include <algorithm>
#include <cmath>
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

void Riser(std::vector<Triangle>& Scene, f32 At, f32 Low, f32 High)
{
	Quad(Scene, {At, Low, -1}, {At, High, -1}, {At, High, 3}, {At, Low, 3});
}

// A raised bar across the corridor, resting on the floor, with vertical sides.
void Sill(std::vector<Triangle>& Scene, f32 First, f32 Last, f32 Height)
{
	Floor(Scene, First, Last, Height, Height);
	Riser(Scene, First, 0, Height);
	Riser(Scene, Last, 0, Height);
}

// Treads from X=1 to a landing at X=3, with vertical risers between them.
std::vector<Triangle> Flight(f32 Depth, f32 Rise)
{
	std::vector<Triangle> Scene;
	Floor(Scene, -1, 1, 0, 0);
	const s32 Count = s32(std::lround(2.f / Depth));
	for (s32 Index = 0; Index < Count; ++Index)
	{
		const f32 At = 1.f + f32(Index) * Depth;
		const f32 Height = f32(Index + 1) * Rise;
		Riser(Scene, At, Height - Rise, Height);
		Floor(Scene, At, At + Depth, Height, Height);
	}
	const f32 Top = f32(Count) * Rise;
	Floor(Scene, 3, 4, Top, Top);
	return Scene;
}

bool Near(f32 Value, f32 Expected)
{
	return std::abs(Value - Expected) <= 1e-5f;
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
	Floor(Layers, 1.5f, 4, .75f, .75f);
	Floor(Layers, 1.5f, 4, 1.15f, 1.15f);
	constexpr Point Middle[]{{1, 1, 0}};
	constexpr Point Branches[]{Middle[0], {2, .75f, 0}, {2, 1.15f, 0}};
	const auto Highest = Generate(Layers, Materials, Corridor, Branches);
	Passed &= Expect(Highest && Highest->size() == 6 && (*Highest)[0].Links[2] == 2, "The feet step onto the highest support within the step limits.");
	Layers.resize(Layers.size() - 2);
	const auto Lower = Generate(Layers, Materials, Corridor, xr_span(Branches).first(2));
	Passed &= Expect(Lower && Lower->size() == 4 && (*Lower)[0].Links[2] == 1, "A lower support within the step limits is used when nothing higher is in reach.");
	Floor(Layers, 1.5f, 4, 1.25f, 1.25f);
	constexpr Point Overhead[]{{2, 1.25f, 0}};
	const auto Under = Generate(Layers, Materials, Corridor, xr_span(Branches).first(2), Overhead);
	Passed &= Expect(!Under && Under.error().Code == GenerateError::UnreachableRequired, "The feet do not step onto a face at or above the head.");
	return Passed;
}

bool CheckStepClearance()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	Corridor.Steps = {.25f, .25f};
	static constexpr Point Lower[]{{1, 0, 0}};
	static constexpr Point Upper[]{{2, .25f, 0}};
	static constexpr Point Both[]{Lower[0], Upper[0]};
	const auto DeniesCrossing = [&](xr_span<const Triangle> Scene, xr_span<const WorldBox> Excluded = {})
	{
		const auto Isolated = Generate(Scene, Materials, Corridor, Both, {}, Excluded);
		const auto Across = Generate(Scene, Materials, Corridor, Lower, Upper, Excluded);
		return Isolated && Isolated->size() == 4 && (*Isolated)[0].Links[2] == NoNode && (*Isolated)[1].Links[0] == NoNode &&
			   !Across && Across.error().Code == GenerateError::UnreachableRequired;
	};
	auto Scene = TwoTreads(.25f);
	Floor(Scene, 1.35f, 1.65f, 1.9f, 1.9f);
	bool Passed = Expect(DeniesCrossing(Scene), "A ceiling over the riser that clears both resting poses blocks the lifted body.");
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

	// A step almost as tall as the body isolates an obstruction that only the lifted body meets.
	Corridor.Standing.Height = 2.5f;
	Corridor.Steps = {2.25f, 2.25f};
	constexpr Point TallUpper[]{{2, 2.25f, 0}};
	constexpr Point TallBoth[]{Lower[0], TallUpper[0]};
	Scene = TwoTreads(2.25f);
	const auto Clear = Generate(Scene, Materials, Corridor, Lower, TallUpper);
	Passed &= Expect(Clear.has_value(), "The test profile permits the clear vertical phase.");
	Floor(Scene, 1.3f, 1.45f, 3.25f, 3.25f);
	const auto Tall = Generate(Scene, Materials, Corridor, TallBoth);
	Passed &= Expect(Tall && Tall->size() == 4 && (*Tall)[0].Links[2] == NoNode && (*Tall)[1].Links[0] == NoNode, "An obstruction above the riser in only the vertical phase blocks the lift and settle.");
	return Passed;
}

constexpr Point RampStart[]{{0, 0, 0}};
constexpr Point RampEnd[]{{5, 1, 0}};

GenerateSettings RampCorridor()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.X = 6;
	Corridor.Arena.Maximum.Z = 1;
	return Corridor;
}

std::vector<Triangle> LandingRamp(f32 Seam = 1.5f)
{
	std::vector<Triangle> Scene;
	Floor(Scene, -1, Seam, 0, 0);
	Floor(Scene, Seam, Seam + 2, 0, 1);
	Floor(Scene, Seam + 2, 6, 1, 1);
	return Scene;
}

bool CheckRampTransitions()
{
	const auto Corridor = RampCorridor();
	auto Scene = LandingRamp();
	const auto Uphill = Generate(Scene, Materials, Corridor, RampStart, RampEnd);
	const auto Downhill = Generate(Scene, Materials, Corridor, RampEnd, RampStart);
	bool Passed = Expect(Uphill && Downhill && Uphill->size() == 6 && Downhill->size() == 6, "A continuous flat-ramp-flat route connects in both directions without any step allowance.");
	if (Uphill)
	{
		const auto Native = SerializedGrid::Write(*Uphill, {11, 1, {}, {1, 0}});
		const auto Grid = Native ? Grid::Read(Native->GetBytes()) : Grid::Read({});
		const auto JoinLinks = [&]
		{
			if (!Grid)
			{
				return false;
			}
			const auto Bottom = Grid->Project({1, 0, 0}, .01f);
			const auto FirstRamp = Grid->Project({2, .25f, 0}, .01f);
			const auto LastRamp = Grid->Project({3, .75f, 0}, .01f);
			const auto Landing = Grid->Project({4, 1, 0}, .01f);
			const auto Nodes = Grid->GetNodes();
			return Bottom && FirstRamp && LastRamp && Landing && Nodes[*Bottom].Links[2] == *FirstRamp &&
				   Nodes[*FirstRamp].Links[0] == *Bottom && Nodes[*LastRamp].Links[2] == *Landing && Nodes[*Landing].Links[0] == *LastRamp;
		};
		Passed &= Expect(JoinLinks(), "Native export preserves flat-to-ramp and ramp-to-flat links at both seams.");
	}
	std::ranges::reverse(Scene);
	const auto Reordered = Generate(Scene, Materials, Corridor, RampStart, RampEnd);
	Passed &= Expect(Reordered && Uphill && SerializeGeneratedNodes(*Reordered) == SerializeGeneratedNodes(*Uphill), "Shuffling the supporting faces preserves the joined route and its node order.");
	for (const f32 Seam : {1.f, 1.125f})
	{
		Scene = LandingRamp(Seam);
		const auto NearSeam = Generate(Scene, Materials, Corridor, RampStart, RampEnd);
		Passed &= Expect(NearSeam && NearSeam->size() == 6, "A footprint spanning the seam remains walkable even when its center is on the seam or both centers are on the same plane.");
	}
	Scene = LandingRamp(1.f);
	constexpr Point AtSeam[]{{1, 0, 0}};
	const auto SeamSeed = Generate(Scene, Materials, Corridor, AtSeam, RampEnd);
	Passed &= Expect(SeamSeed && SeamSeed->size() == 6, "The flat and ramp at the exact same height form one standing node at the seam.");
	auto AlongSeam = Corridor;
	AlongSeam.Arena.Maximum.Z = 2;
	constexpr Point Along[]{{1, 0, 1}};
	const auto Sideways = Generate(Scene, Materials, AlongSeam, AtSeam, Along);
	const u32 Forward = Sideways && !Sideways->empty() ? Sideways->front().Links[1] : NoNode;
	Passed &= Expect(Sideways && Forward < Sideways->size() && (*Sideways)[Forward].Position.Z == 1, "A rail running exactly along the seam uses its shared support height.");

	Scene.clear();
	Quad(Scene, {-1, 0, -1}, {-1, 0, 1}, {2, 0, 1}, {1, 0, -1});
	Quad(Scene, {1, 0, -1}, {2, 0, 1}, {4, 1, 1}, {3, 1, -1});
	Quad(Scene, {3, 1, -1}, {4, 1, 1}, {6, 1, 1}, {6, 1, -1});
	const auto Oblique = Generate(Scene, Materials, Corridor, RampStart, RampEnd);
	Passed &= Expect(Oblique && Oblique->size() == 6, "An oblique seam connects when it intersects all three rails at different points.");
	for (auto& Face : Scene)
	{
		for (auto& Vertex : Face.Points)
		{
			std::swap(Vertex.X, Vertex.Z);
		}
		std::swap(Face.Points[0], Face.Points[1]);
	}
	auto AlongZ = Corridor;
	std::swap(AlongZ.Arena.Maximum.X, AlongZ.Arena.Maximum.Z);
	constexpr Point EndZ[]{{0, 1, 5}};
	const auto OtherAxis = Generate(Scene, Materials, AlongZ, RampStart, EndZ);
	Passed &= Expect(OtherAxis && OtherAxis->size() == 6, "Oblique seams also connect on the forward and back native axis.");
	return Passed;
}

bool CheckRampSweep()
{
	auto Corridor = RampCorridor();
	static constexpr Point Flat[]{{1, 0, 0}};
	static constexpr Point Slope[]{{2, .25f, 0}};
	static constexpr Point Both[]{Flat[0], Slope[0]};
	const auto DeniesCrossing = [&](xr_span<const Triangle> Scene, xr_span<const WorldBox> Excluded = {})
	{
		const auto Isolated = Generate(Scene, Materials, Corridor, Both, {}, Excluded);
		const auto Up = Generate(Scene, Materials, Corridor, Flat, Slope, Excluded);
		const auto Down = Generate(Scene, Materials, Corridor, Slope, Flat, Excluded);
		return Isolated && Isolated->size() >= 2 && (*Isolated)[0].Links[2] == NoNode && (*Isolated)[1].Links[0] == NoNode &&
			   !Up && Up.error().Code == GenerateError::UnreachableRequired && !Down && Down.error().Code == GenerateError::UnreachableRequired;
	};
	auto Scene = LandingRamp();
	Floor(Scene, 1.4f, 1.6f, 1.75f, 1.75f);
	bool Passed = Expect(DeniesCrossing(Scene), "A ceiling that only intersects the swept join blocks both directions.");
	Scene = LandingRamp();
	Floor(Scene, 1.62f, 1.66f, 1.84f, 1.84f);
	Passed &= Expect(DeniesCrossing(Scene), "A ceiling above flat headroom can still intersect the raised sweep on the ramp side.");
	Scene = LandingRamp();
	Wall(Scene, 1.55f, .17f, .22f, 9);
	Passed &= Expect(DeniesCrossing(Scene), "An invisible blocker across an outer part of the footprint blocks the join.");
	constexpr WorldBox Excluded[]{{{1.48f, .5f, -.1f}, {1.56f, 1.f, .1f}}};
	Passed &= Expect(DeniesCrossing(LandingRamp(), Excluded), "A forbidden volume halfway through the join blocks the route.");

	Scene.clear();
	Floor(Scene, -1, 1.45f, 0, 0);
	Floor(Scene, 1.55f, 3.5f, .025f, 1);
	Passed &= Expect(DeniesCrossing(Scene), "A ramp whose plane meets the flat floor across a hole remains disconnected.");
	Scene.clear();
	Floor(Scene, -1, 1.5f, 0, 0);
	Floor(Scene, 1.5f, 3.5f, 0, 1, 0, -1, .1f);
	Floor(Scene, 1.625f, 3.5f, .0625f, 1, 0, .1f, 1);
	Passed &= Expect(DeniesCrossing(Scene), "A seam that is continuous at the center still fails when a side rail crosses a gap.");

	Scene.clear();
	Floor(Scene, -1, 1.5f, 0, 0);
	Floor(Scene, 1.5f, 3.5f, .125f, 1.125f);
	constexpr Point Lip[]{{2, .375f, 0}};
	Corridor.Steps = {.5f, .5f};
	const auto Raised = Generate(Scene, Materials, Corridor, Flat, Lip);
	Passed &= Expect(Raised.has_value(), "A vertical lip at a flat-ramp boundary is a step within the step limits.");
	Scene = LandingRamp();
	Floor(Scene, 1.35f, 1.45f, 1.81f, 1.81f);
	Passed &= Expect(Generate(Scene, Materials, Corridor, Flat, Slope).has_value(), "A ceiling over the flat portion is checked at the actual floor height.");
	constexpr WorldBox AboveFlat[]{{{1.35f, 1.81f, -.1f}, {1.45f, 1.85f, .1f}}};
	Passed &= Expect(Generate(LandingRamp(), Materials, Corridor, Flat, Slope, AboveFlat).has_value(), "An exclusion over only the flat portion is checked against local headroom rather than the highest point of the ramp.");
	Scene = LandingRamp();
	Wall(Scene, 1.55f, .17f, .22f, 7);
	Passed &= Expect(Generate(Scene, Materials, Corridor, Flat, Slope).has_value(), "Passable decoration stays passable across the seam.");
	return Passed;
}

std::vector<Triangle> TwoRamps(f32 Before, f32 After, f32 Seam = 1.5f)
{
	std::vector<Triangle> Scene;
	Floor(Scene, -1, Seam, (-1 - Seam) * Before, 0);
	Floor(Scene, Seam, 6, 0, (6 - Seam) * After);
	return Scene;
}

bool CheckRampBends()
{
	auto Corridor = RampCorridor();
	Corridor.Arena.Minimum.Y = -2;
	bool Passed = true;
	for (const f32 After : {.5f, -.25f})
	{
		auto Scene = TwoRamps(.25f, After);
		const Point Start[]{{0, -.375f, 0}}, End[]{{5, 3.5f * After, 0}};
		const auto Across = Generate(Scene, Materials, Corridor, Start, End);
		const auto Reverse = Generate(Scene, Materials, Corridor, End, Start);
		Passed &= Expect(Across && Reverse && Across->size() == 6 && Reverse->size() == 6, "A continuous change of grade or crest connects both ways without step allowances.");
		if (Across)
		{
			const auto Native = SerializedGrid::Write(*Across, {11, 1, {}, {1, 0}});
			const auto Reloaded = Native ? Grid::Read(Native->GetBytes()) : Grid::Read({});
			if (Expect(Reloaded.has_value(), "The joined ramps survive native serialization."))
			{
				const auto First = Reloaded->Project({1, -.125f, 0}, .01f);
				const auto Second = Reloaded->Project({2, After * .5f, 0}, .01f);
				const auto Nodes = Reloaded->GetNodes();
				Passed &= Expect(First && Second && Nodes[*First].Links[2] == *Second && Nodes[*Second].Links[0] == *First, "Native export keeps both directional links across the different supporting planes.");
			}
			else
			{
				Passed = false;
			}
		}
	}
	auto Valley = TwoRamps(-.25f, .5f, 2.f);
	constexpr Point Seam[]{{2, 0, 0}}, Ends[]{{0, .5f, 0}, {5, 1.5f, 0}};
	const auto AtSeam = Generate(Valley, Materials, Corridor, Seam, Ends);
	Passed &= Expect(AtSeam && AtSeam->size() == 6 && AtSeam->front().Position.Y == 0 && SerializedGrid::Write(*AtSeam, {11, 1, {}, {1, 0}}).has_value(), "Two nonflat planes under a valley seam produce one standing node that reaches both sides.");
	std::ranges::reverse(Valley);
	const auto Reordered = Generate(Valley, Materials, Corridor, Seam, Ends);
	Passed &= Expect(Reordered && AtSeam && SerializeGeneratedNodes(*Reordered) == SerializeGeneratedNodes(*AtSeam), "The standing plane and links at the seam are deterministic under face reordering.");
	auto SideCorridor = Corridor;
	SideCorridor.Arena.Maximum.Z = 2;
	constexpr Point Along[]{{2, 0, 1}};
	const auto Sideways = Generate(Valley, Materials, SideCorridor, Seam, Along);
	const u32 Forward = Sideways && !Sideways->empty() ? Sideways->front().Links[1] : NoNode;
	Passed &= Expect(Sideways && Forward < Sideways->size() && (*Sideways)[Forward].Position.Z == 1, "A sideways link along the shared seam uses one native node at each center.");

	std::vector<Triangle> Oblique;
	Quad(Oblique, {-1, -.625f, -1}, {-1, -.625f, 1}, {2, .125f, 1}, {1, -.125f, -1});
	Quad(Oblique, {1, -.125f, -1}, {2, .125f, 1}, {6, 2.125f, 1}, {6, 2.375f, -1});
	constexpr Point ObliqueStart[]{{0, -.375f, 0}}, ObliqueEnd[]{{5, 1.75f, 0}};
	const auto AcrossOblique = Generate(Oblique, Materials, Corridor, ObliqueStart, ObliqueEnd);
	Passed &= Expect(AcrossOblique && AcrossOblique->size() == 6, "An oblique seam joins at a different height on each travel rail.");
	for (auto& Face : Oblique)
	{
		for (auto& Vertex : Face.Points)
		{
			std::swap(Vertex.X, Vertex.Z);
		}
		std::swap(Face.Points[0], Face.Points[1]);
	}
	std::swap(Corridor.Arena.Maximum.X, Corridor.Arena.Maximum.Z);
	constexpr Point EndZ[]{{0, 1.75f, 5}};
	const auto AlongZ = Generate(Oblique, Materials, Corridor, ObliqueStart, EndZ);
	Passed &= Expect(AlongZ && AlongZ->size() == 6, "An oblique ramp join works on the other native axis as well.");
	return Passed;
}

bool CheckRampBendClearance()
{
	const auto Corridor = RampCorridor();
	static constexpr Point Before[]{{1, -.125f, 0}}, After[]{{2, .25f, 0}};
	static constexpr Point Both[]{Before[0], After[0]};
	const auto DeniesCrossing = [&](xr_span<const Triangle> Scene, xr_span<const WorldBox> Excluded = {})
	{
		const auto Resting = Generate(Scene, Materials, Corridor, Both, {}, Excluded);
		const auto Across = Generate(Scene, Materials, Corridor, Before, After, Excluded);
		const auto Reverse = Generate(Scene, Materials, Corridor, After, Before, Excluded);
		return Resting && Resting->size() >= 2 && (*Resting)[0].Links[2] == NoNode && (*Resting)[1].Links[0] == NoNode &&
			   !Across && Across.error().Code == GenerateError::UnreachableRequired && !Reverse && Reverse.error().Code == GenerateError::UnreachableRequired;
	};
	auto Scene = TwoRamps(.25f, .5f);
	Floor(Scene, 1.62f, 1.66f, 1.84f, 1.84f);
	bool Passed = Expect(DeniesCrossing(Scene), "A ceiling that clears the shallower plane still blocks the actual raised sweep.");
	Scene = TwoRamps(.25f, .5f);
	Wall(Scene, 1.55f, .17f, .22f, 9);
	Passed &= Expect(DeniesCrossing(Scene), "An invisible obstacle on the outer swept width blocks the ramp join.");
	constexpr WorldBox Excluded[]{{{1.48f, .4f, -.1f}, {1.56f, .9f, .1f}}};
	Passed &= Expect(DeniesCrossing(TwoRamps(.25f, .5f), Excluded), "A forbidden volume meeting only the join blocks both directions.");

	Scene.clear();
	Floor(Scene, -1, 1.5f, -.625f, 0);
	Floor(Scene, 1.5f, 6, 0, 2.25f, 0, -1, .1f);
	Floor(Scene, 1.625f, 6, .0625f, 2.25f, 0, .1f, 3);
	Passed &= Expect(DeniesCrossing(Scene), "A gap in a side rail blocks a join with continuous center support.");

	auto Stepped = Corridor;
	Stepped.Steps = {.5f, .5f};
	Scene.clear();
	Floor(Scene, -1, 1.5f, -.625f, 0);
	Floor(Scene, 1.5f, 6, .125f, 2.375f);
	constexpr Point UpperLip[]{{2, .375f, 0}};
	const auto Lip = Generate(Scene, Materials, Stepped, Before, UpperLip);
	Passed &= Expect(Lip.has_value(), "A vertical lip between ramps is a step within the step limits.");
	Scene.clear();
	Floor(Scene, -1, 1.5f, -.625f, 0);
	Floor(Scene, 1.5f, 6, .125f, 1.25f);
	constexpr Point ParallelUpper[]{{2, .25f, 0}};
	const auto Parallel = Generate(Scene, Materials, Stepped, Before, ParallelUpper);
	Passed &= Expect(Parallel.has_value(), "A lip between parallel offset ramps is a step within the step limits.");
	const auto Offset = Generate(Scene, Materials, Corridor, Before, ParallelUpper);
	Passed &= Expect(!Offset && Offset.error().Code == GenerateError::UnreachableRequired, "Parallel offset ramps do not join without steps.");

	Scene = TwoRamps(.25f, .5f);
	Floor(Scene, 1.35f, 1.4f, 1.79f, 1.79f);
	Passed &= Expect(Generate(Scene, Materials, Corridor, Before, After).has_value(), "Headroom over only the lower ramp is checked against its local floor plane.");
	auto ShallowProfile = Corridor;
	ShallowProfile.Standing.MaxSlopeDegrees = 20;
	const auto Steep = Generate(TwoRamps(.25f, .5f), Materials, ShallowProfile, Before, After);
	Passed &= Expect(!Steep && Steep.error().Code == GenerateError::UnreachableRequired, "Each plane at the join must qualify under the standing slope limit.");
	return Passed;
}

GenerateSettings CrouchCorridor()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	Corridor.Crouching = BodyDimensions{.15f, 1.1f};
	return Corridor;
}

bool CheckCrouchRoutes()
{
	auto Corridor = CrouchCorridor();
	std::vector<Triangle> Scene;
	Floor(Scene, -1, 4, 0, 0);
	Floor(Scene, 1.35f, 1.65f, 1.3f, 1.3f);
	const auto Crossing = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	bool Passed = Expect(Crossing && Crossing->size() == 4, "A ceiling between standable nodes opens a crouch-only edge.");
	if (Crossing && Crossing->size() == 4)
	{
		const auto& Before = (*Crossing)[1];
		const auto& After = (*Crossing)[2];
		Passed &= Expect(Before.Position.X == 1 && After.Position.X == 2, "The low ceiling lies between the two centers.");
		Passed &= Expect(Before.Crouch && After.Crouch && !Before.Crouch->Required && !After.Crouch->Required,
			"Both poses fit at either end of the ceiling.");
		Passed &= Expect(Before.Links[2] == NoNode && After.Links[0] == NoNode, "The standing sweeps hit the ceiling.");
		Passed &= Expect(Before.Crouch && After.Crouch && Before.Crouch->Links[2] == 2 && After.Crouch->Links[0] == 1,
			"Both crouching sweeps clear the ceiling.");
		const auto Recipe = SerializeGeneratedNodes(*Crossing);
		Passed &= Expect(Recipe.starts_with("arena_baked_nodes 2 0 0 -\n") && Recipe.contains("1 0 0 126 0 0 0 - - - both 0 - 2 -\n"), "Recipe v2 records both native-order link sets and the node's stance capability.");
		const auto Native = SerializedGrid::Write(*Crossing, {11, 1, {}, {1, 0}});
		Passed &= Expect(!Native && Native.error().Code == WriteError::UnsupportedStance, "Native level.ai cannot discard deliberate stance data.");
	}
	auto StandingOnly = Corridor;
	StandingOnly.Crouching.reset();
	const auto NoCrouch = Generate(Scene, Materials, StandingOnly, Origin, OtherEnd);
	Passed &= Expect(!NoCrouch && NoCrouch.error().Code == GenerateError::UnreachableRequired, "Standing-only generation still rejects the same route.");

	Scene.clear();
	Floor(Scene, -1, 4, 0, 0);
	Floor(Scene, .6f, 2.4f, 1.3f, 1.3f);
	const auto Inside = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	const bool HasCorridor = Expect(Inside && Inside->size() == 4, "The low corridor is reachable.");
	Passed &= HasCorridor;
	if (HasCorridor)
	{
		const auto& Under = (*Inside)[1];
		const auto& Exit = (*Inside)[3];
		Passed &= Expect(Under.Crouch && Under.Crouch->Required && Under.Crouch->Links[2] == 2,
			"The node under the roof has a crouching continuation.");
		Passed &= Expect(Under.Links == xr_array{NoNode, NoNode, NoNode, NoNode}, "The crouch-only node has no standing links.");
		Passed &= Expect(Exit.Crouch && !Exit.Crouch->Required, "Both poses fit past the end of the roof.");
	}
	constexpr Point UnderCeiling[]{{1, 0, 0}};
	const auto FromCrouch = Generate(Scene, Materials, Corridor, UnderCeiling, OtherEnd);
	Passed &= Expect(FromCrouch && FromCrouch->front().Crouch && FromCrouch->front().Crouch->Required, "An opted-in seed can start crouched where only the smaller pose fits.");
	Scene.clear();
	Floor(Scene, -1, .07f, 0, 0);
	Floor(Scene, .12f, 4, 0, 0);
	Floor(Scene, .07f, .12f, 0, 0, 0, -1, .13f);
	Floor(Scene, .07f, .12f, 0, 0, 0, .17f);
	Floor(Scene, 1.65f, 2.4f, 1.3f, 1.3f);
	const auto SmallHole = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	const bool HasRoute = Expect(SmallHole && SmallHole->size() == 4, "The route after the small hole is reachable.");
	Passed &= HasRoute;
	if (HasRoute)
	{
		const auto& Start = SmallHole->front();
		const auto& Transition = (*SmallHole)[1];
		const auto& Low = (*SmallHole)[2];
		Passed &= Expect(!Start.Crouch && Start.Links[2] == 1, "A crouch rail over a small hole forces the route to start standing.");
		Passed &= Expect(Transition.Crouch && !Transition.Crouch->Required && Transition.Crouch->Links[2] == 2,
			"The next node allows a stance change before entering the low section.");
		Passed &= Expect(Low.Crouch && Low.Crouch->Required, "Entering the low section requires crouching.");
		Passed &= Expect(SerializeGeneratedNodes(*SmallHole).contains("0 0 0 126 0 0 - - 1 - standing - - - -\n"),
			"The mixed recipe marks the first node as standing-only.");
	}
	const BakedNode IsolatedCrouch[]{{{0, 0, 0}, 126, 0, 0, {NoNode, NoNode, NoNode, NoNode}, CrouchTraversal{true}}};
	const auto Native = SerializedGrid::Write(IsolatedCrouch, {11, 1, {}, {1, 0}});
	Passed &= Expect(!Native && Native.error().Code == WriteError::UnsupportedStance && Native.error().Node == 0, "The native writer also rejects a crouch-only node with no outgoing links.");
	return Passed;
}

bool CheckCrouchSweeps()
{
	auto Corridor = CrouchCorridor();
	std::vector<Triangle> Scene;
	Floor(Scene, -1, 4, 0, 0);
	Wall(Scene, 1.5f, -1, -.175f, 0);
	Wall(Scene, 1.5f, .175f, 1, 0);
	const auto Narrow = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	bool Passed = Expect(Narrow && Narrow->size() == 4 && (*Narrow)[1].Crouch && (*Narrow)[1].Crouch->Links[2] == 2 && (*Narrow)[1].Links[2] == NoNode, "Crouched width as well as headroom controls the swept link.");
	auto TooWide = Corridor;
	TooWide.Crouching->HalfWidth = .2f;
	const auto Wide = Generate(Scene, Materials, TooWide, Origin, OtherEnd);
	Passed &= Expect(!Wide && Wide.error().Code == GenerateError::UnreachableRequired, "A doorway narrower than both poses leaves both links absent.");
	constexpr WorldBox Excluded[]{{{1.4f, .5f, -.1f}, {1.6f, .8f, .1f}}};
	const auto Forbidden = Generate(Scene, Materials, Corridor, Origin, OtherEnd, Excluded);
	Passed &= Expect(!Forbidden && Forbidden.error().Code == GenerateError::UnreachableRequired, "Exclusions still block the crouch sweep.");

	auto Ramp = RampCorridor();
	Ramp.Crouching = Corridor.Crouching;
	constexpr Point Flat[]{{1, 0, 0}}, Slope[]{{2, .25f, 0}};
	Scene = LandingRamp();
	Floor(Scene, 1.4f, 1.6f, 1.25f, 1.25f);
	const auto RampLink = Generate(Scene, Materials, Ramp, Flat, Slope);
	Passed &= Expect(RampLink && RampLink->front().Crouch && RampLink->front().Crouch->Links[2] != NoNode && RampLink->front().Links[2] == NoNode, "Crouch clearance is evaluated on both halves of a flat-ramp seam.");
	Scene = LandingRamp();
	Floor(Scene, 1.58f, 1.65f, 1.12f, 1.12f);
	const auto LowRamp = Generate(Scene, Materials, Ramp, Flat, Slope);
	Passed &= Expect(!LowRamp && LowRamp.error().Code == GenerateError::UnreachableRequired, "The ramp-side headroom is measured from the local floor for crouch clearance too.");

	Scene = LandingRamp(1.f);
	Floor(Scene, .65f, 1.35f, 1.3f, 1.3f);
	constexpr Point FromSeam[]{{1, 0, 0}}, OnRamp[]{{2, .5f, 0}};
	const auto Seam = Generate(Scene, Materials, Ramp, FromSeam, OnRamp);
	const auto AtSeam = [](const BakedNode& Node) { return Node.Position.X == 1; };
	Passed &= Expect(Seam && Seam->front().Crouch && Seam->front().Crouch->Required && Seam->front().Crouch->Links[2] != NoNode,
		"A crouch-only seed at a supported seam connects to the ramp.");
	Passed &= Expect(Seam && std::ranges::count_if(*Seam, AtSeam) == 1, "The supported seam resolves to a single node.");
	std::ranges::reverse(Scene);
	const auto Reordered = Generate(Scene, Materials, Ramp, FromSeam, OnRamp);
	Passed &= Expect(Seam && Reordered && SerializeGeneratedNodes(*Seam) == SerializeGeneratedNodes(*Reordered), "Reordering collision faces preserves the crouch links and source IDs.");

	Corridor.Steps = {1.3f, 0.f};
	Scene.clear();
	Floor(Scene, -1, 4, 0, 0);
	Floor(Scene, 1.5f, 4, 1.3f, 1.3f);
	const auto Stacked = Generate(Scene, Materials, Corridor, Flat, OtherEnd);
	if (Expect(Stacked && Stacked->front().Crouch && Stacked->front().Links[2] < Stacked->size() && Stacked->front().Crouch->Links[2] < Stacked->size(), "Each stance has a valid eastward connection at the raised walkway."))
	{
		const auto& From = Stacked->front();
		Passed &= Expect((*Stacked)[From.Links[2]].Position.Y == 1.3f && (*Stacked)[From.Crouch->Links[2]].Position.Y == 0.f, "The standing step and the crouching lower continuation keep different destinations in the same slot.");
	}
	else
	{
		Passed = false;
	}

	Corridor.Steps = {.25f, 0.f};
	Scene = TwoTreads(.25f);
	Floor(Scene, 1.35f, 1.65f, 1.9f, 1.9f);
	const auto Step = Generate(Scene, Materials, Corridor, Flat, Slope);
	Passed &= Expect(Step && Step->front().Crouch && Step->front().Crouch->Links[2] != NoNode && Step->front().Links[2] == NoNode, "The room over a riser is checked for the chosen stance.");
	const auto ReverseStep = Generate(Scene, Materials, Corridor, Slope, Flat);
	Passed &= Expect(!ReverseStep && ReverseStep.error().Code == GenerateError::UnreachableRequired, "The crouch link respects the same directional step-down limit.");
	for (const BodyDimensions Invalid : {BodyDimensions{-.1f, 1.f}, BodyDimensions{.35f, 1.f}, BodyDimensions{.15f, 2.f}, BodyDimensions{.15f, std::numeric_limits<f32>::quiet_NaN()}})
	{
		auto Bad = Corridor;
		Bad.Crouching = Invalid;
		const auto Rejected = Generate(Scene, Materials, Bad, Flat);
		Passed &= Expect(!Rejected && Rejected.error().Code == GenerateError::InvalidSettings, "The crouch body must be finite, positive and fit within the standing dimensions.");
	}
	return Passed;
}

// Corrugated ground on a half-meter lattice, with vertex heights alternating by the given amplitude.
std::vector<Triangle> Bumps(f32 Height)
{
	std::vector<Triangle> Scene;
	const auto At = [&](s32 I, s32 J)
	{
		return Point{f32(I) * .5f, (I + J) % 2 ? Height : -Height, f32(J) * .5f};
	};
	for (s32 X = -2; X < 8; ++X)
	{
		for (s32 Z = -2; Z < 2; ++Z)
		{
			Quad(Scene, At(X, Z), At(X, Z + 1), At(X + 1, Z + 1), At(X + 1, Z));
		}
	}
	return Scene;
}

bool CheckRoughGround()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	auto Rough = Corridor;
	Rough.Roughness = .1f;
	const auto Chained = [](const std::expected<std::vector<BakedNode>, GenerateIssue>& Nodes)
	{
		return Nodes && Nodes->size() == 4 && (*Nodes)[0].Links[2] == 1 && (*Nodes)[1].Links[2] == 2 && (*Nodes)[2].Links[2] == 3 &&
			   (*Nodes)[3].Links[0] == 2;
	};

	const auto Uneven = Bumps(.04f);
	const auto Planar = Generate(Uneven, Materials, Corridor, Origin, OtherEnd);
	bool Passed = Expect(Chained(Planar), "Continuous corrugated ground within the slope limit is walkable without roughness.");
	const auto Fitted = Generate(Uneven, Materials, Rough, Origin, OtherEnd);
	Passed &= Expect(Chained(Fitted) && std::ranges::all_of(*Fitted, [](const BakedNode& Node)
															 { return std::abs(Node.Position.Y) <= .04f; }),
					 "Ground within the roughness fits a plane per node and links every column.");
	const auto Craggy = Generate(Bumps(.2f), Materials, Rough, Origin);
	Passed &= Expect(!Craggy && Craggy.error().Code == GenerateError::InvalidSeed, "Ground beyond the roughness still has no standing layer.");

	std::vector<Triangle> Ridge;
	Floor(Ridge, -1, 4, 0, 0);
	Floor(Ridge, 1.48f, 1.5f, 0, .05f);
	Floor(Ridge, 1.5f, 1.52f, .05f, 0);
	const auto Blocked = Generate(Ridge, Materials, Corridor, Origin, OtherEnd);
	Passed &= Expect(!Blocked && Blocked.error().Code == GenerateError::UnreachableRequired, "A planar grid treats a low ridge as an obstruction.");
	const auto Crossed = Generate(Ridge, Materials, Rough, Origin, OtherEnd);
	Passed &= Expect(Chained(Crossed) && std::ranges::all_of(*Crossed, [](const BakedNode& Node)
															  { return Node.Position.Y == 0.f && Node.Plane == 126; }),
					 "Steep facets within the roughness support the sweep, and planar support keeps exact flat planes.");

	std::vector<Triangle> Slab;
	Floor(Slab, -1, 4, 0, 0);
	Floor(Slab, 1.5f, 4, .08f, .08f);
	const auto Separate = Generate(Slab, Materials, Corridor, Origin, OtherEnd);
	Passed &= Expect(!Separate && Separate.error().Code == GenerateError::UnreachableRequired, "A planar grid does not blend a low slab into the ground.");
	const auto Blended = Generate(Slab, Materials, Rough, Origin, OtherEnd);
	Passed &= Expect(Chained(Blended) && (*Blended)[1].Position.Y == 0.f && (*Blended)[2].Position.Y == .08f && (*Blended)[3].Position.Y == .08f,
					 "Rough neighbors change planes at the bisector and rest on the highest support.");
	Slab.clear();
	Floor(Slab, -1, 1.5f, 0, 0);
	Floor(Slab, 1.5f, 4, .2f, .2f);
	Quad(Slab, {1.5f, 0, -1}, {1.5f, .2f, -1}, {1.5f, .2f, 1}, {1.5f, 0, 1});
	const auto Ledge = Generate(Slab, Materials, Rough, Origin, OtherEnd);
	Passed &= Expect(!Ledge && Ledge.error().Code == GenerateError::UnreachableRequired, "A rise beyond the roughness does not blend without a step.");

	std::vector<Triangle> Stair;
	Floor(Stair, -1, 1.5f, 0, .05f);
	Floor(Stair, 1.5f, 4, .3f, .3f);
	Quad(Stair, {1.5f, .05f, -1}, {1.5f, .3f, -1}, {1.5f, .3f, 1}, {1.5f, .05f, 1});
	auto Climb = Corridor;
	Climb.Steps = {.3f, .3f};
	constexpr Point Tread[]{{3, .3f, 0}};
	const auto FlatOnly = Generate(Stair, Materials, Climb, Origin, Tread);
	Passed &= Expect(Chained(FlatOnly) && (*FlatOnly)[2].Position.Y == .3f, "Steps start from sloped ground without roughness.");
	Climb.Roughness = .02f;
	const auto Stepped = Generate(Stair, Materials, Climb, Origin, Tread);
	Passed &= Expect(Chained(Stepped) && (*Stepped)[1].Plane != 126 && (*Stepped)[2].Position.Y == .3f,
					 "Rough ground steps from a sloped plane using the rise between the centers.");
	return Passed;
}

bool CheckWalkSurface()
{
	auto Corridor = Settings;
	Corridor.Arena.Maximum.Z = 1;
	auto Stepping = Corridor;
	Stepping.Steps = {.25f, .25f};
	const auto Chained = [](const std::expected<std::vector<BakedNode>, GenerateIssue>& Nodes)
	{
		return Nodes && Nodes->size() == 4 && (*Nodes)[0].Links[2] == 1 && (*Nodes)[1].Links[2] == 2 && (*Nodes)[2].Links[2] == 3 &&
			   (*Nodes)[3].Links[0] == 2 && (*Nodes)[2].Links[0] == 1 && (*Nodes)[1].Links[0] == 0;
	};

	std::vector<Triangle> Scene;
	Floor(Scene, -1, 4, 0, 0);
	Sill(Scene, 1.4f, 1.6f, .2f);
	const auto Barred = Generate(Scene, Materials, Corridor, Origin, OtherEnd);
	bool Passed = Expect(!Barred && Barred.error().Code == GenerateError::UnreachableRequired, "A sill above the contact height blocks a corridor without steps.");
	const auto Over = Generate(Scene, Materials, Stepping, Origin, OtherEnd);
	Passed &= Expect(Chained(Over) && std::ranges::all_of(*Over, [](const BakedNode& Node)
														   { return Node.Position.Y == 0.f; }),
					 "Steps cross a sill between floors at the same height in both directions.");
	Scene.resize(2);
	Sill(Scene, .9f, 1.1f, .2f);
	const auto Straddle = Generate(Scene, Materials, Stepping, Origin, OtherEnd);
	Passed &= Expect(Chained(Straddle) && (*Straddle)[1].Position.Y == .2f && (*Straddle)[2].Position.Y == 0.f,
					 "A node over a sill narrower than the body rests on the sill when the floor beside it is within the step limits.");
	auto Upper = Scene;
	Floor(Upper, -1, 4, 1.95f, 1.95f);
	const auto Headroom = Generate(Upper, Materials, Stepping, Origin, OtherEnd);
	Passed &= Expect(!Headroom && Headroom.error().Code == GenerateError::UnreachableRequired, "Headroom is measured from the sill the feet rest on.");

	const auto Stairs = Flight(.25f, .2f);
	constexpr Point Landing[]{{3, 1.6f, 0}};
	const auto Climb = Generate(Stairs, Materials, Stepping, Origin, Landing);
	Passed &= Expect(Chained(Climb) && Near((*Climb)[1].Position.Y, .2f) && Near((*Climb)[2].Position.Y, 1.f) && Near((*Climb)[3].Position.Y, 1.6f),
					 "A flight with several risers per cell connects both ways within the step limits.");
	auto Reversed = Stairs;
	std::ranges::reverse(Reversed);
	const auto Shuffled = Generate(Reversed, Materials, Stepping, Origin, Landing);
	Passed &= Expect(Climb && Shuffled && SerializeGeneratedNodes(*Climb) == SerializeGeneratedNodes(*Shuffled), "The flight is deterministic under face reordering.");
	auto UpOnly = Stepping;
	UpOnly.Steps = {.25f, 0.f};
	const auto Ascent = Generate(Stairs, Materials, UpOnly, Origin, Landing);
	const auto Descent = Generate(Stairs, Materials, UpOnly, Landing, Origin);
	Passed &= Expect(Ascent && !Descent && Descent.error().Code == GenerateError::UnreachableRequired, "Every riser of a flight honors the directional step limits.");
	auto Short = Stepping;
	Short.Steps = {.15f, .15f};
	const auto Tall = Generate(Stairs, Materials, Short, Origin, Landing);
	Passed &= Expect(!Tall && Tall.error().Code == GenerateError::UnreachableRequired, "A riser above the step limit blocks the flight.");
	auto Low = Stairs;
	Floor(Low, 1.75f, 2.25f, 2.7f, 2.7f);
	const auto Cramped = Generate(Low, Materials, Stepping, Origin, Landing);
	Passed &= Expect(!Cramped && Cramped.error().Code == GenerateError::UnreachableRequired, "Headroom over a flight is measured from the treads beneath it.");

	std::vector<Triangle> Chamfer;
	Floor(Chamfer, -1, 1.5f, 0, 0);
	Floor(Chamfer, 1.5f, 1.6f, 0, .2f);
	Floor(Chamfer, 1.6f, 4, .2f, .2f);
	constexpr Point Raised[]{{3, .2f, 0}};
	const auto Sloped = Generate(Chamfer, Materials, Stepping, Origin, Raised);
	Passed &= Expect(Chained(Sloped) && (*Sloped)[2].Position.Y == .2f, "A steep riser within the step limits is a step.");
	const auto Flat = Generate(Chamfer, Materials, Corridor, Origin, Raised);
	Passed &= Expect(!Flat && Flat.error().Code == GenerateError::UnreachableRequired, "A steep riser above the contact height needs steps.");
	std::vector<Triangle> Cliff;
	Floor(Cliff, -1, 1.5f, 0, 0);
	Floor(Cliff, 1.5f, 2.f, 0, .9f);
	Floor(Cliff, 2.f, 4, .9f, .9f);
	constexpr Point Top[]{{3, .9f, 0}};
	const auto Climbed = Generate(Cliff, Materials, Stepping, Origin, Top);
	Passed &= Expect(!Climbed && Climbed.error().Code == GenerateError::UnreachableRequired, "A steep face that rises more than a step is not walkable.");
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
	for (const f32 Invalid : {-.1f, std::numeric_limits<f32>::quiet_NaN(), std::numeric_limits<f32>::infinity()})
	{
		Bad = Settings;
		Bad.Roughness = Invalid;
		const auto BadRoughness = Generate(Scene, Materials, Bad, Origin);
		Passed &= Expect(!BadRoughness && BadRoughness.error().Code == GenerateError::InvalidSettings, "Roughness must be finite and nonnegative.");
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
	Passed &= CheckRampTransitions();
	Passed &= CheckRampSweep();
	Passed &= CheckRampBends();
	Passed &= CheckRampBendClearance();
	Passed &= CheckCrouchRoutes();
	Passed &= CheckCrouchSweeps();
	Passed &= CheckRoughGround();
	Passed &= CheckWalkSurface();
	Passed &= CheckLayersAndErrors();
	if (Passed)
	{
		std::puts("Arena walk grid generator checks passed");
	}
	return Passed;
}
} // namespace ArenaWalkGridGeneratorTests

