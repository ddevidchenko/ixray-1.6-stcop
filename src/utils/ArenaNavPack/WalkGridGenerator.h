#pragma once

#include "GameMaterialReader.h"
#include "NativeGridWriter.h"

#include <optional>
#include <string>

namespace Multiplayer::ArenaWalkGrid
{
struct WorldBox
{
	Point Minimum;
	Point Maximum;
};

using BodyDimensions = ArenaNavigation::StanceClearance;

struct StandingProfile
{
	f32 HalfWidth;
	f32 Height;
	f32 MaxSlopeDegrees;
};

// World units. Zero disables height changes in that direction.
struct StepLimits
{
	f32 MaxUp = 0.f;
	f32 MaxDown = 0.f;
};

struct GenerateSettings
{
	WorldBox Arena;
	StandingProfile Standing;
	f32 CellSize;
	f32 HeightTolerance;
	StepLimits Steps{};
	// Optional nested body profile. Both stances share the slope and step limits.
	std::optional<BodyDimensions> Crouching{};
	// World units. Supporting faces may deviate this far from a node plane inside its footprint,
	// and rough neighbors may change planes halfway between centers. Zero requires planar support.
	f32 Roughness = 0.f;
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
[[nodiscard]] std::string SerializeGeneratedNodes(xr_span<const BakedNode> Nodes, std::optional<ArenaNavigation::StanceProfile> Profile = {});
const char* Describe(GenerateError Code);
} // namespace Multiplayer::ArenaWalkGrid

