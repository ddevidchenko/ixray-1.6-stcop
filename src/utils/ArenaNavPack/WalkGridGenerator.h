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

// World units. The feet may step or run up and down steep faces by these heights while moving.
// Zero disables height changes in that direction. A body never steps onto a face above its head.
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
	// World units. Faces up to this height above the feet touch the ground rather than block the
	// body, and the feet may change height by this much in either direction without steps.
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

