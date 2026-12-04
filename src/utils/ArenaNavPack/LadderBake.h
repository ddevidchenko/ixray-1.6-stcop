#pragma once

#include "CFormReader.h"
#include "WalkGrid.h"
#include "../../xrGame/Multiplayer/ArenaNavigationPackage.h"

#include <vector>

namespace Multiplayer::ArenaLadders::Bake
{
using ArenaNavigation::Bytes;

enum class SpawnStatus { Ready, Invalid, Unsupported };
struct Ladder
{
	xr_string_view Name, Material;
	std::optional<Geometry> Shape;
	bool Deathmatch;
};

using ArenaWalkGrid::WalkNode;
using ArenaCollision::Triangle;
enum class CandidateStatus
{
	Ready, Disabled, DuplicateName, InvalidShape, UnsupportedGeometry,
	MissingLower, MissingUpper, BlockedLower, BlockedUpper, Incompatible, MissingLadder
};
struct Candidate
{
	CandidateStatus Status;
	u32 Lower = NoLink;
	u32 Upper = NoLink;
	f32 Cost = 0.f;
};

SpawnStatus ReadSpawn(Bytes Data, std::vector<Ladder>& Ladders);
std::vector<Candidate> FindCandidates(xr_span<const Ladder> Ladders, xr_span<const WalkNode> Nodes,
	xr_span<const Triangle> Triangles);
CandidateStatus CheckAuthoredLadder(xr_string_view Name, const WalkNode& Lower, const WalkNode& Upper,
	xr_span<const Ladder> Ladders, xr_span<const Triangle> Triangles);
const char* Describe(CandidateStatus Status);
}
