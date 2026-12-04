#pragma once

#include "GameMaterialReader.h"
#include "NativeGridWriter.h"

#include <string>

namespace Multiplayer::ArenaWalkGrid
{
struct WorldBox
{
	Point Minimum;
	Point Maximum;
};

struct StandingProfile
{
	f32 HalfWidth;
	f32 Height;
	f32 MaxSlopeDegrees;
};

struct GenerateSettings
{
	WorldBox Arena;
	StandingProfile Standing;
	f32 CellSize;
	f32 HeightTolerance;
};

enum class GenerateError
{
	InvalidSettings,
	InvalidExclusion,
	InvalidTriangle,
	InvalidMaterial,
	MissingSeeds,
	InvalidSeed,
	AmbiguousSeed,
	UnreachableRequired,
	NodeLimit
};

struct GenerateIssue
{
	GenerateError Code;
	std::size_t Index = 0;
	u16 MaterialId = 0;
};

[[nodiscard]] std::expected<std::vector<BakedNode>, GenerateIssue> Generate(
	xr_span<const ArenaCollision::Triangle> Triangles, const ArenaCollision::MaterialTable& Materials, const GenerateSettings& Settings, xr_span<const Point> Seeds, xr_span<const Point> Required = {}, xr_span<const WorldBox> Excluded = {}
);
[[nodiscard]] std::string SerializeGeneratedNodes(xr_span<const BakedNode> Nodes);
const char* Describe(GenerateError Code);
} // namespace Multiplayer::ArenaWalkGrid

