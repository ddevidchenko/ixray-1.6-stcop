#pragma once

#include "../../xrGame/Multiplayer/ArenaLadderGeometry.h"

#include <expected>
#include <functional>
#include <optional>
#include <vector>

namespace Multiplayer::ArenaCollision
{
using ArenaLadders::Point;
using Bytes = xr_span<const u8>;

struct Triangle
{
	xr_array<Point, 3> Points;
	u16 MaterialId = 0;
};

enum class Error
{
	InvalidDescriptor,
	MissingPart,
	InvalidVersion,
	InvalidSize,
	InvalidVertex,
	InvalidIndex,
	CountMismatch,
};

struct Issue
{
	Error Code;
	std::optional<u32> Part;
};

// The provider returns one numbered part at a time. An empty buffer denotes a missing part.
using PartReader = std::function<std::vector<u8>(u32 Part)>;

[[nodiscard]] std::expected<std::vector<Triangle>, Issue> ReadCForm(Bytes Main, const PartReader& ReadPart = {});
const char* Describe(Error Code);
} // namespace Multiplayer::ArenaCollision

