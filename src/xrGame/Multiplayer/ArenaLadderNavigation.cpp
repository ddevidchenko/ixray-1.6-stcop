#include "StdAfx.h"
#include "ArenaLadderNavigation.h"
#include "ArenaLadderGeometry.h"
#include "ArenaStanceRoute.h"
#include "ArenaStanceMovement.h"
#include "../ClimableObject.h"
#include "../Level.h"
#include "../PHMovementControl.h"
#include "../restricted_object.h"

namespace Multiplayer
{
using namespace ArenaLadders;

namespace
{
Point LadderPoint(const Fvector& Vector)
{
	return {Vector.x, Vector.y, Vector.z};
}
}

bool ArenaLadderNavigation::Load(xr_string_view Map, xr_string_view Version, xr_span<const u8> GridBytes)
{
	using namespace ArenaNavigation;
	const auto Report = [&](Result Error)
	{
		Msg("! Arena navigation: map=%.*s version=%.*s file=%s reason=%s",
			int(Map.size()), Map.data(), int(Version.size()), Version.data(), Error.File.data(), Describe(Error.Code));
		return false;
	};

	if (!FS.exist("$level$", PackageName))
	{
		return Report(Issue(Status::MissingPackage));
	}
	auto Package = FS.rg_open("$level$", PackageName);
	if (!Package)
	{
		return Report(Issue(Status::UnreadableAsset));
	}
	if (Package->length() <= 0 || Package->length() > MaxPackageBytes)
	{
		return Report(Issue(Status::InvalidSize));
	}

	auto Collision = FS.rg_open("$level$", "level.cform");
	if (!Collision || Collision->length() <= 0)
	{
		return Report(Issue(Status::UnreadableAsset, "level.cform"));
	}
	static_assert(sizeof(hdrCFORM) == CollisionHeaderSize);
	const Bytes CollisionBytes{static_cast<const u8*>(Collision->pointer()), std::size_t(Collision->length())};
	const auto Parts = ReadCollisionParts(CollisionBytes);
	if (!Parts)
	{
		return Report(Issue(Status::InvalidPartCount, "level.cform"));
	}

	const auto& Header = Grid.header();
	const Identity Expected{Map, Version, AgentProfile,
		{{Header.guid().g[0], Header.guid().g[1]}, Header.vertex_count()}, *Parts};
	xr_vector<Record> Records;
	xr_unique_ptr<CReaderGuarded> Reader;
	std::optional<StanceTable> Table;
	const xr_string_view Text(static_cast<const char*>(Package->pointer()), std::size_t(Package->length()));
	const auto Checked = LoadRoutingPackage(Text, Expected, Records, Table, [&](xr_string_view Name)
	{
		if (Name == "level.ai" || Name == "level.cform")
		{
			return AssetDigest{AssetState::Present, Sha256(Name == "level.ai" ? GridBytes : CollisionBytes)};
		}

		const char* Alias = Name == "gamemtl.xr" ? _game_data_ : "$level$";
		// The validator passes only schema-defined, NUL-terminated file names.
		if (!FS.exist(Alias, Name.data()))
		{
			return AssetDigest{};
		}
		auto Input = FS.rg_open(Alias, Name.data());
		if (!Input || Input->length() <= 0)
		{
			return AssetDigest{AssetState::Unreadable};
		}
		return AssetDigest{AssetState::Present,
			Sha256({static_cast<const u8*>(Input->pointer()), std::size_t(Input->length())})};
	}, [&]() -> StanceAsset
	{
		if (!FS.exist("$level$", StanceName))
		{
			return {};
		}
		Reader.reset(new CReaderGuarded(FS.r_open("$level$", StanceName)));
		const auto& Input = *Reader;
		if (!Input || Input->length() <= 0)
		{
			return {AssetState::Unreadable};
		}
		return {AssetState::Present, {static_cast<const u8*>(Input->pointer()), std::size_t(Input->length())}};
	});
	if (Checked.Code != Status::Ready)
	{
		return Report(Checked);
	}

	for (const auto& Record : Records)
	{
		auto Match = std::find_if(Bindings.begin(), Bindings.end(), [&](const Binding& Candidate)
		{
			return xr_string_view(Candidate.Name) == Record.Name;
		});
		const u32 Index = u32(Match - Bindings.begin());
		if (Match == Bindings.end())
		{
			Bindings.push_back({xr_string(Record.Name), {}, {}});
		}
		Links.push_back({Index, Record.Travel, Record.Entry, Record.Exit, Record.Cost});
	}
	std::stable_sort(Links.begin(), Links.end(), [](const Edge& Left, const Edge& Right)
	{
		return Left.Entry < Right.Entry;
	});
	StanceReader = std::move(Reader);
	Stances = Table;
	Msg("Arena navigation: map=%.*s version=%.*s profile=%s file=%s links=%u stances=%u",
		int(Map.size()), Map.data(), int(Version.size()), Version.data(), ArenaNavigation::AgentProfile.data(),
		ArenaNavigation::PackageName, u32(Links.size()), u32(Stances.has_value()));
	return true;
}

void ArenaLadderNavigation::Register(const CClimableObject& Ladder)
{
	for (auto& Binding : Bindings)
	{
		if (Binding.Name == Ladder.cName().c_str())
		{
			Binding.Objects.push_back(Ladder.ID());
			++Binding.Revision;
			if (Binding.Objects.size() > 1)
			{
				Msg("! Arena ladders: duplicate live ladder name %s", Binding.Name.c_str());
			}
			return;
		}
	}
}

void ArenaLadderNavigation::Unregister(const CClimableObject& Ladder)
{
	for (auto& Binding : Bindings)
	{
		if (std::erase(Binding.Objects, Ladder.ID()))
		{
			++Binding.Revision;
		}
	}
}

CClimableObject* ArenaLadderNavigation::Resolve(u32 Index, u16 Owner) const
{
	const auto& Edge = Links[Index];
	const auto& Binding = Bindings[Edge.BindingId];
	if (Binding.Objects.size() != 1 || !Binding.Reservation.Available(Owner))
	{
		return nullptr;
	}
	auto* Object = Level().Objects.net_Find(Binding.Objects.front());
	auto* GameObject = Object ? Object->cast_game_object() : nullptr;
	auto* Ladder = GameObject && !GameObject->getDestroy() ? GameObject->cast_climable_object() : nullptr;
	if (!Ladder)
	{
		return nullptr;
	}

	Fvector Lower, Upper, Axis, Normal;
	Ladder->LowerPoint(Lower);
	Ladder->UpperPoint(Upper);
	if (Ladder->DDAxis(Axis) <= EPS_L || Ladder->DDNorm(Normal) <= EPS_L ||
		!SupportsClimbing(LadderPoint(Lower), LadderPoint(Upper), LadderPoint(Axis), LadderPoint(Normal)))
	{
		return nullptr;
	}

	const auto Entry = Grid.vertex_position(Edge.Entry);
	const auto Exit = Grid.vertex_position(Edge.Exit);
	const bool Up = Edge.Travel == Direction::Up;
	if (!MatchesLandings(LadderPoint(Lower), LadderPoint(Upper), LadderPoint(Up ? Entry : Exit), LadderPoint(Up ? Exit : Entry)))
	{
		return nullptr;
	}
	return Ladder;
}

bool ArenaLadderNavigation::Acquire(u32 Index, u16 Owner)
{
	return Resolve(Index, Owner) && Bindings[Links[Index].BindingId].Reservation.TryAcquire(Owner);
}

void ArenaLadderNavigation::Release(u32 Index, u16 Owner)
{
	Bindings[Links[Index].BindingId].Reservation.Release(Owner);
}

bool ArenaLadderNavigation::SameLadder(u32 First, u32 Second) const
{
	return Links[First].BindingId == Links[Second].BindingId;
}

bool ArenaLadderNavigation::AllowsStandingSpawn(u32 Node) const
{
	return Grid.valid_vertex_id(Node) && Grid.is_accessible(Node) && (!Stances || Stances->AllowsStanding(Node));
}

std::optional<ArenaNavigation::StanceClearance> ArenaLadderNavigation::BakedStandingClearance() const
{
	const auto Profile = Stances ? Stances->Profile() : std::nullopt;
	return Profile ? std::optional{Profile->Standing} : std::nullopt;
}

bool ArenaLadderNavigation::AtLanding(u32 Node, const Fvector& Position) const
{
	return Grid.inside(Node, Position) && Grid.vertex_position(Node).distance_to_xz_sqr(Position) <= _sqr(0.24f) &&
		std::abs(Grid.vertex_plane_y(Node, Position.x, Position.z) - Position.y) <= 0.2f;
}

u32 ArenaLadderNavigation::ProjectWalkVertex(const Fvector& Feet) const
{
	if (!Grid.valid_vertex_position(Feet))
	{
		return ArenaMovement::Segment::Invalid;
	}
	const auto HeightError = [&](u32 Vertex)
	{
		return Grid.valid_vertex_id(Vertex) ? std::abs(Grid.vertex_plane_y(Vertex, Feet.x, Feet.z) - Feet.y) : flt_max;
	};
	const u32 Below = Grid.vertex_id(Feet);
	Fvector Raised = Feet;
	Raised.y += ArenaMovement::WalkVerticalTolerance;
	const u32 Near = Grid.valid_vertex_position(Raised) ? Grid.vertex_id(Raised) : Below;
	const u32 Closest = HeightError(Near) < HeightError(Below) ? Near : Below;
	return HeightError(Closest) <= ArenaMovement::WalkVerticalTolerance ? Closest : ArenaMovement::Segment::Invalid;
}

std::optional<NPCStance::Dimensions> ArenaLadderNavigation::StanceTarget(u32 Node, ArenaNavigation::RoutePose Target,
	const std::optional<NPCStance::BodyProfile>& Body) const
{
	if (!Stances || !Stances->AllowsStanding(Node) || !Stances->AllowsCrouching(Node))
	{
		return {};
	}
	return ArenaNavigation::BoundStanceTarget(Target, Stances->Profile(), Body);
}

bool ArenaLadderNavigation::Plan(const CRestrictedObject& Restrictions, const CPHMovementControl& Physics, u16 Owner,
	u32 Start, u32 Goal, std::optional<ArenaNavigation::RoutePose> LastApplied, u32 Budget,
	const ArenaMovement::Recovery& Recovery, u32 Now, xr_vector<ArenaNavigation::RouteStep>& Path) const
{
	Path.clear();
	if (!Grid.valid_vertex_id(Start) || !Grid.valid_vertex_id(Goal) || !Restrictions.accessible(Goal))
	{
		return false;
	}

	const auto Profile = Stances ? Stances->Profile() : std::nullopt;
	const auto Body = Profile ? Physics.ArenaStanceBody() : std::nullopt;
	const auto Request = ArenaMovement::MakeStanceRouteRequest(Start, Goal, !Stances || Stances->AllowsStanding(Goal), Body, LastApplied);
	const auto Bound = Request ? ArenaNavigation::BindStanceRequest(*Request, Profile, Body) : std::nullopt;
	if (!Bound)
	{
		return false;
	}
	const auto Target = Grid.vertex_position(Goal);
	// Scope the native masks for static/dynamic obstacles to this synchronous query.
	Restrictions.add_border(Start, Goal);
	const xr_scope_exit RemoveBorder([&] { Restrictions.remove_border(); });
	const auto Estimate = [&](u32 Vertex) { return Grid.vertex_position(Vertex).distance_to(Target); };
	const auto Eligible = [&](u32 Node) { return Grid.is_accessible(Node) && Restrictions.accessible(Node); };
	const f32 CellSize = Grid.header().cell_size();
	const auto WalkCost = [&](u32 From, u32 To) -> std::optional<f32>
	{
		if (!Eligible(To) || Recovery.AvoidsWalk(Now, From, To))
		{
			return {};
		}
		return std::max(CellSize, Grid.vertex_position(From).distance_to(Grid.vertex_position(To)));
	};
	const auto LadderEdges = [&](u32 From, auto Visit)
	{
		const auto Position = Grid.vertex_position(From);
		for (auto It = std::lower_bound(Links.begin(), Links.end(), From, [](const Edge& Edge, u32 Node)
		{
			return Edge.Entry < Node;
		}); It != Links.end() && It->Entry == From; ++It)
		{
			const u32 Index = u32(It - Links.begin());
			if (Eligible(It->Exit) && Resolve(Index, Owner) &&
				!Recovery.AvoidsLadder(Now, Index, [&](u32 First, u32 Second) { return SameLadder(First, Second); }))
			{
				Visit(It->Exit, Index, std::max(It->Cost, Position.distance_to(Grid.vertex_position(It->Exit))));
			}
		}
	};
	// A transition costs one cell of route distance. The motor owns its actual timing.
	return ArenaNavigation::FindStanceRoute(Stances ? &*Stances : nullptr, *Bound, Budget, Path, CellSize,
		[&](u32 From, u8 Slot) { return Grid.vertex(From)->link(Slot); }, WalkCost, LadderEdges, Estimate,
		[&](u32 Node, ArenaNavigation::RoutePose TargetPose)
		{
			return Eligible(Node) && !Recovery.AvoidsStance(Now, Node, TargetPose);
		}) == RouteResult::Found;
}
}
