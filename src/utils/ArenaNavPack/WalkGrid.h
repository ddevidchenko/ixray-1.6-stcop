#pragma once

#include "../../xrGame/Multiplayer/ArenaLadderGeometry.h"

#include <expected>
#include <optional>
#include <vector>

namespace Multiplayer::ArenaWalkGrid
{
using ArenaLadders::Point;
using Bytes = xr_span<const u8>;
inline constexpr u32 NoNode = u32(-1);

struct WalkNode
{
	Point Position{};
	bool CanEnter = false;
	bool CanLeave = false;
	xr_array<u32, 4> Links{NoNode, NoNode, NoNode, NoNode};
	u32 PackedCell = 0;
};

enum class ImportError
{
	InvalidHeader,
	InvalidNodePosition
};

struct ImportIssue
{
	ImportError Code;
	u32 Node = NoNode;
};

enum class Visit : u8
{
	Unreached,
	Reached,
	Excluded
};
enum class ReachabilityError
{
	MissingSeeds,
	InvalidSeed,
	InvalidExclusion,
	ExcludedSeed
};

struct ReachabilityIssue
{
	ReachabilityError Code;
	u32 Node = NoNode;
};

class Grid
{
public:
	[[nodiscard]] static std::expected<Grid, ImportIssue> Read(Bytes Data);
	[[nodiscard]] xr_span<const WalkNode> GetNodes() const noexcept { return Nodes; }
	[[nodiscard]] const xr_array<u64, 2>& GetGuid() const noexcept { return Guid; }
	// Project to a unique nearest node center in the same horizontal cell.
	[[nodiscard]] std::optional<u32> Project(Point Position, f32 HeightTolerance) const noexcept;
	[[nodiscard]] std::expected<std::vector<Visit>, ReachabilityIssue> FindReachable(
		xr_span<const u32> Seeds, xr_span<const u32> Excluded = {}
	) const;

private:
	Grid() = default;

	std::vector<WalkNode> Nodes;
	xr_array<u64, 2> Guid{};
	Point Minimum{};
	Point Maximum{};
	f32 CellSize = 0.f;
	u32 Rows = 0;
	u32 Columns = 0;
};
} // namespace Multiplayer::ArenaWalkGrid

