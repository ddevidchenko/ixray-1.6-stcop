#pragma once

#include "WalkGrid.h"
#include "../../xrGame/Multiplayer/ArenaNavigationPackage.h"

#include <functional>
#include <optional>

namespace Multiplayer::ArenaWalkGrid
{
struct CrouchTraversal
{
	bool Required = false;
	xr_array<u32, 4> Links{NoNode, NoNode, NoNode, NoNode};
};

// Plane and cover words are already encoded in native format. Links use source IDs.
struct BakedNode
{
	Point Position;
	u16 Plane;
	u16 HighCover;
	u16 LowCover;
	xr_array<u32, 4> Links{NoNode, NoNode, NoNode, NoNode};
	// Absent for standing-only nodes. A present entry carries a separate set of crouching links.
	std::optional<CrouchTraversal> Crouch{};
};

struct CoverWords
{
	u16 High;
	u16 Low;
};

// Samples from a finite, decoded native node center.
using CoverSampler = std::function<CoverWords(Point)>;

struct WriteOptions
{
	u32 Version;
	f32 CellSize;
	// Fresh bakes leave the source GUID and hash empty.
	xr_array<u64, 2> SourceGuid;
	xr_array<u64, 2> OutputGuid;
	ArenaNavigation::Digest SourceHash{};
};

enum class WriteError
{
	UnsupportedVersion,
	InvalidNodeCount,
	InvalidGuid,
	InvalidSourceIdentity,
	InvalidCellSize,
	InvalidBounds,
	InvalidPosition,
	DuplicatePosition,
	InvalidLink,
	UnsupportedStance
};

struct WriteIssue
{
	WriteError Code;
	u32 Node = NoNode;
};

[[nodiscard]] u32 MaxWritableNodes(u32 Version) noexcept;
const char* Describe(WriteError Code);

class SerializedGrid
{
public:
	[[nodiscard]] static std::expected<SerializedGrid, WriteIssue> Write(xr_span<const BakedNode> Nodes, const WriteOptions& Options, const CoverSampler& SampleCover = {});
	[[nodiscard]] Bytes GetBytes() const noexcept { return Data; }
	[[nodiscard]] xr_span<const u32> GetOldToNew() const noexcept { return OldToNew; }
	[[nodiscard]] const xr_array<u64, 2>& GetSourceGuid() const noexcept { return SourceGuid; }
	[[nodiscard]] const ArenaNavigation::Digest& GetSourceHash() const noexcept { return SourceHash; }
	[[nodiscard]] const xr_array<u64, 2>& GetGuid() const noexcept { return Guid; }
	[[nodiscard]] std::optional<u32> MapNode(u32 SourceNode) const noexcept;

private:
	SerializedGrid() = default;

	std::vector<u8> Data;
	std::vector<u32> OldToNew;
	xr_array<u64, 2> SourceGuid{};
	xr_array<u64, 2> Guid{};
	ArenaNavigation::Digest SourceHash{};
};
} // namespace Multiplayer::ArenaWalkGrid

