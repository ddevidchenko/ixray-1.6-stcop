#pragma once

#include "LadderBake.h"

#include <expected>
#include <functional>
#include <string>

namespace Multiplayer::ArenaWalkGrid
{
class SerializedGrid;
}

namespace Multiplayer::ArenaAnnotations
{
using ArenaLadders::Point;
using ArenaWalkGrid::WalkNode;

inline constexpr std::size_t MaxSourceBytes = 64 * 1024;
inline constexpr std::size_t MaxAreas = 128;
inline constexpr std::size_t MaxAreaNodes = 256;

struct Identity
{
	xr_string_view Map;
	xr_string_view Version;
	xr_array<u64, 2> GridGuid;
	ArenaNavigation::Digest GridHash;
};

struct Bounds
{
	Point Minimum;
	Point Maximum;
};

enum class LinkKind
{
	Ladder,
	Jump,
	Drop,
	Door
};
enum class Direction
{
	Up,
	Down,
	Forward
};
enum class AreaKind
{
	Cover,
	Avoid,
	Arena
};

struct Link
{
	LinkKind Kind;
	xr_string_view Name;
	Direction Travel;
	u32 Entry;
	u32 Exit;
	f32 Cost;
	u32 Line;
};

struct Area
{
	AreaKind Kind;
	xr_string_view Name;
	Bounds Extent;
	std::vector<u32> Nodes;
};

struct Source
{
	Bounds ArenaBounds;
	std::vector<Link> Links;
	std::vector<Area> Areas;
	xr_array<u64, 2> GridGuid{};
	ArenaNavigation::Digest GridHash{};
};

enum class Error
{
	InvalidHeader,
	InvalidIdentity,
	WrongMap,
	WrongGrid,
	UnsupportedProfile,
	InvalidBounds,
	InvalidRecord,
	InvalidDirection,
	UnsupportedAbility,
	InvalidEndpoint,
	InvalidCost,
	DuplicateName,
	AreaOutsideBounds,
	InvalidAreaNode,
	MissingLadderEvidence,
	InvalidLanding,
	LimitExceeded
};

struct Issue
{
	Error Code;
	u32 Line;
	ArenaLadders::Bake::CandidateStatus Landing = ArenaLadders::Bake::CandidateStatus::Ready;
};

using CheckLadder = std::function<ArenaLadders::Bake::CandidateStatus(xr_string_view Name, const WalkNode& Lower, const WalkNode& Upper)>;

// Names in a successful result borrow the source bytes. The callback verifies the exact authored pair.
[[nodiscard]] std::expected<Source, Issue> Validate(xr_string_view Text, const Identity& Expected, xr_span<const WalkNode> Nodes, const CheckLadder& VerifyLadder = {});
struct RemapIssue
{
	Error Code;
	u32 Node = ArenaWalkGrid::NoNode;
};

// Remap verified source IDs and bind them to the new bytes. Revalidate geometry before packaging.
[[nodiscard]] std::expected<Source, RemapIssue> RemapNodes(Source Annotations, const ArenaWalkGrid::SerializedGrid& Grid);
[[nodiscard]] std::string Serialize(const Source& Data, xr_string_view Map, xr_string_view Version);
const char* Describe(Error Code);
} // namespace Multiplayer::ArenaAnnotations

