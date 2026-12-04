#pragma once

#include "GameMaterialReader.h"
#include "NativeGridWriter.h"

namespace Multiplayer::ArenaCover
{
enum class Error
{
	InvalidTriangle,
	InvalidMaterial
};

struct Issue
{
	Error Code;
	std::size_t Index;
	u16 MaterialId = 0;
};

// Builds a sampler with its own immutable static collision index.
[[nodiscard]] std::expected<ArenaWalkGrid::CoverSampler, Issue> Build(
	xr_span<const ArenaCollision::Triangle> Triangles, const ArenaCollision::MaterialTable& Materials
);
const char* Describe(Error Code);
} // namespace Multiplayer::ArenaCover

