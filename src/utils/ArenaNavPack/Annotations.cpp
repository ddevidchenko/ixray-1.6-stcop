#include "Annotations.h"
#include "NativeGridWriter.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace Multiplayer::ArenaAnnotations
{
namespace
{
using ArenaLadders::Detail::NextLine;
using ArenaLadders::Detail::Number;
using ArenaLadders::Detail::Token;

constexpr std::pair<xr_string_view, LinkKind> LinkNames[]{
	{"ladder", LinkKind::Ladder},
	{"jump", LinkKind::Jump},
	{"drop", LinkKind::Drop},
	{"door", LinkKind::Door},
};
constexpr std::pair<xr_string_view, Direction> DirectionNames[]{
	{"up", Direction::Up},
	{"down", Direction::Down},
	{"forward", Direction::Forward},
};
constexpr std::pair<xr_string_view, AreaKind> AreaNames[]{
	{"cover", AreaKind::Cover},
	{"avoid", AreaKind::Avoid},
	{"arena", AreaKind::Arena},
};

template <class Kind, std::size_t Size>
std::optional<Kind> FindKind(xr_string_view Text, const std::pair<xr_string_view, Kind> (&Names)[Size])
{
	const auto Match = std::ranges::find(Names, Text, &std::pair<xr_string_view, Kind>::first);
	return Match == std::end(Names) ? std::nullopt : std::optional(Match->second);
}

template <class Kind, std::size_t Size>
xr_string_view NameOf(Kind Value, const std::pair<xr_string_view, Kind> (&Names)[Size])
{
	const auto Match = std::ranges::find(Names, Value, &std::pair<xr_string_view, Kind>::second);
	return Match == std::end(Names) ? xr_string_view{} : Match->first;
}

void WriteBounds(std::ostream& Output, const Bounds& Extent)
{
	for (const Point Value : {Extent.Minimum, Extent.Maximum})
	{
		Output << ' ' << Value.X << ' ' << Value.Y << ' ' << Value.Z;
	}
}

bool IsName(xr_string_view Name)
{
	return !Name.empty() && Name.size() < 64 && std::ranges::all_of(Name, [](char Char)
																	{ return Char >= 33 && Char <= 126; });
}

bool ReadPoint(xr_string_view& Line, Point& Value)
{
	return Number(Token(Line), Value.X) && Number(Token(Line), Value.Y) && Number(Token(Line), Value.Z) && ArenaLadders::Finite(Value);
}

bool ReadBounds(xr_string_view& Line, Bounds& Extent)
{
	return ReadPoint(Line, Extent.Minimum) && ReadPoint(Line, Extent.Maximum) &&
		   Extent.Minimum.X < Extent.Maximum.X && Extent.Minimum.Y < Extent.Maximum.Y && Extent.Minimum.Z < Extent.Maximum.Z;
}

bool Contains(const Bounds& Extent, Point Position)
{
	return Position.X >= Extent.Minimum.X && Position.X <= Extent.Maximum.X &&
		   Position.Y >= Extent.Minimum.Y && Position.Y <= Extent.Maximum.Y &&
		   Position.Z >= Extent.Minimum.Z && Position.Z <= Extent.Maximum.Z;
}

bool SupportsDirection(LinkKind Kind, Direction Travel)
{
	switch (Kind)
	{
		case LinkKind::Ladder:
			return Travel == Direction::Up || Travel == Direction::Down;
		case LinkKind::Drop:
			return Travel == Direction::Down;
		case LinkKind::Jump:
		case LinkKind::Door:
			return Travel == Direction::Forward;
	}
	return false;
}

std::expected<Link, Error> ReadLink(xr_string_view Line, u32 LineNumber, const Bounds& Extent, xr_span<const WalkNode> Nodes)
{
	const auto Kind = FindKind(Token(Line), LinkNames);
	const auto Name = Token(Line);
	const auto Travel = FindKind(Token(Line), DirectionNames);
	u32 Entry, Exit;
	if (!Kind || !IsName(Name) || !Number(Token(Line), Entry) || !Number(Token(Line), Exit))
	{
		return std::unexpected(Error::InvalidRecord);
	}
	if (!Travel || !SupportsDirection(*Kind, *Travel))
	{
		return std::unexpected(Error::InvalidDirection);
	}
	f32 Cost;
	if (!Number(Token(Line), Cost) || !std::isfinite(Cost) || Cost <= 0.f)
	{
		return std::unexpected(Error::InvalidCost);
	}
	if (!Token(Line).empty())
	{
		return std::unexpected(Error::InvalidRecord);
	}
	if (Entry >= Nodes.size() || Exit >= Nodes.size() || Entry == Exit ||
		!Contains(Extent, Nodes[Entry].Position) || !Contains(Extent, Nodes[Exit].Position))
	{
		return std::unexpected(Error::InvalidEndpoint);
	}
	if (*Kind != LinkKind::Ladder)
	{
		return std::unexpected(Error::UnsupportedAbility);
	}
	const auto EntryY = Nodes[Entry].Position.Y;
	const auto ExitY = Nodes[Exit].Position.Y;
	if (*Travel == Direction::Up ? ExitY <= EntryY : ExitY >= EntryY)
	{
		return std::unexpected(Error::InvalidDirection);
	}
	return Link{*Kind, Name, *Travel, Entry, Exit, Cost, LineNumber};
}

std::expected<Area, Error> ReadArea(xr_string_view Line, const Bounds& Arena, xr_span<const WalkNode> Nodes)
{
	const auto Kind = FindKind(Token(Line), AreaNames);
	const auto Name = Token(Line);
	if (!Kind || !IsName(Name))
	{
		return std::unexpected(Error::InvalidRecord);
	}
	Area Result{*Kind, Name, {}, {}};
	if (!ReadBounds(Line, Result.Extent))
	{
		return std::unexpected(Error::InvalidBounds);
	}
	if (!Contains(Arena, Result.Extent.Minimum) || !Contains(Arena, Result.Extent.Maximum))
	{
		return std::unexpected(Error::AreaOutsideBounds);
	}
	for (auto Word = Token(Line); !Word.empty(); Word = Token(Line))
	{
		if (Result.Nodes.size() == MaxAreaNodes)
		{
			return std::unexpected(Error::LimitExceeded);
		}
		u32 Node;
		if (!Number(Word, Node) || Node >= Nodes.size() || !Contains(Result.Extent, Nodes[Node].Position) ||
			std::ranges::find(Result.Nodes, Node) != Result.Nodes.end())
		{
			return std::unexpected(Error::InvalidAreaNode);
		}
		Result.Nodes.push_back(Node);
	}
	if (*Kind == AreaKind::Cover && Result.Nodes.empty())
	{
		return std::unexpected(Error::InvalidAreaNode);
	}
	return Result;
}
} // namespace

std::expected<Source, Issue> Validate(xr_string_view Text, const Identity& Expected, xr_span<const WalkNode> Nodes, const CheckLadder& VerifyLadder)
{
	if (Text.size() > MaxSourceBytes)
	{
		return std::unexpected(Issue{Error::LimitExceeded, 1});
	}
	auto Header = NextLine(Text);
	if (Token(Header) != "arena_annotations" || Token(Header) != "1" || !Token(Header).empty())
	{
		return std::unexpected(Issue{Error::InvalidHeader, 1});
	}
	auto MapLine = NextLine(Text);
	const auto MapTag = Token(MapLine);
	const auto Map = Token(MapLine);
	const auto Version = Token(MapLine);
	const auto Profile = Token(MapLine);
	if (MapTag != "map" || !ArenaNavigation::IsIdentifier(Map, 63) || !ArenaNavigation::IsIdentifier(Version, 31, true) ||
		Profile.empty() || !Token(MapLine).empty())
	{
		return std::unexpected(Issue{Error::InvalidIdentity, 2});
	}
	if (Map != Expected.Map || Version != Expected.Version)
	{
		return std::unexpected(Issue{Error::WrongMap, 2});
	}
	if (Profile != ArenaNavigation::AgentProfile)
	{
		return std::unexpected(Issue{Error::UnsupportedProfile, 2});
	}
	auto GridLine = NextLine(Text);
	const auto GridTag = Token(GridLine);
	const auto Low = Token(GridLine);
	const auto High = Token(GridLine);
	const auto Hash = Token(GridLine);
	xr_array<u64, 2> Guid;
	if (GridTag != "grid" || !Number(Low, Guid[0], 16) || !Number(High, Guid[1], 16) || !ArenaNavigation::IsDigest(Hash) || !Token(GridLine).empty())
	{
		return std::unexpected(Issue{Error::InvalidIdentity, 3});
	}
	if (Guid != Expected.GridGuid || !std::ranges::equal(Hash, Expected.GridHash))
	{
		return std::unexpected(Issue{Error::WrongGrid, 3});
	}
	Source Result{};
	Result.GridGuid = Expected.GridGuid;
	Result.GridHash = Expected.GridHash;
	auto BoundsLine = NextLine(Text);
	if (Token(BoundsLine) != "bounds" || !ReadBounds(BoundsLine, Result.ArenaBounds) || !Token(BoundsLine).empty())
	{
		return std::unexpected(Issue{Error::InvalidBounds, 4});
	}

	u32 LineNumber = 4;
	while (!Text.empty())
	{
		++LineNumber;
		auto Line = NextLine(Text);
		const auto Record = Token(Line);
		if (Record == "link")
		{
			if (Result.Links.size() == ArenaLadders::MaxLinks)
			{
				return std::unexpected(Issue{Error::LimitExceeded, LineNumber});
			}
			const auto Link = ReadLink(Line, LineNumber, Result.ArenaBounds, Nodes);
			if (!Link)
			{
				return std::unexpected(Issue{Link.error(), LineNumber});
			}
			if (std::ranges::any_of(Result.Links, [&](const auto& Existing)
									{ return Existing.Name == Link->Name && Existing.Travel == Link->Travel; }))
			{
				return std::unexpected(Issue{Error::DuplicateName, LineNumber});
			}
			Result.Links.push_back(*Link);
		}
		else if (Record == "area")
		{
			if (Result.Areas.size() == MaxAreas)
			{
				return std::unexpected(Issue{Error::LimitExceeded, LineNumber});
			}
			auto Area = ReadArea(Line, Result.ArenaBounds, Nodes);
			if (!Area)
			{
				return std::unexpected(Issue{Area.error(), LineNumber});
			}
			if (std::ranges::any_of(Result.Areas, [&](const auto& Existing)
									{ return Existing.Name == Area->Name; }))
			{
				return std::unexpected(Issue{Error::DuplicateName, LineNumber});
			}
			Result.Areas.push_back(std::move(*Area));
		}
		else if (!Record.empty())
		{
			return std::unexpected(Issue{Error::InvalidRecord, LineNumber});
		}
	}
	for (const auto& Link : Result.Links)
	{
		if (!VerifyLadder)
		{
			return std::unexpected(Issue{Error::MissingLadderEvidence, Link.Line});
		}
		const bool IsUp = Link.Travel == Direction::Up;
		const auto Landing = VerifyLadder(Link.Name, Nodes[IsUp ? Link.Entry : Link.Exit], Nodes[IsUp ? Link.Exit : Link.Entry]);
		if (Landing != ArenaLadders::Bake::CandidateStatus::Ready)
		{
			return std::unexpected(Issue{Error::InvalidLanding, Link.Line, Landing});
		}
	}
	return Result;
}

std::expected<Source, RemapIssue> RemapNodes(Source Annotations, const ArenaWalkGrid::SerializedGrid& Grid)
{
	if (Annotations.GridGuid == xr_array<u64, 2>{} || Annotations.GridGuid != Grid.GetSourceGuid() ||
		Annotations.GridHash != Grid.GetSourceHash())
	{
		return std::unexpected(RemapIssue{Error::WrongGrid});
	}
	for (auto& Link : Annotations.Links)
	{
		for (u32* Endpoint : {&Link.Entry, &Link.Exit})
		{
			const auto Mapped = Grid.MapNode(*Endpoint);
			if (!Mapped)
			{
				return std::unexpected(RemapIssue{Error::InvalidEndpoint, *Endpoint});
			}
			*Endpoint = *Mapped;
		}
	}
	for (auto& Area : Annotations.Areas)
	{
		for (u32& Node : Area.Nodes)
		{
			const auto Mapped = Grid.MapNode(Node);
			if (!Mapped)
			{
				return std::unexpected(RemapIssue{Error::InvalidAreaNode, Node});
			}
			Node = *Mapped;
		}
	}
	Annotations.GridGuid = Grid.GetGuid();
	Annotations.GridHash = ArenaNavigation::Sha256(Grid.GetBytes());
	return Annotations;
}

std::string Serialize(const Source& Data, xr_string_view Map, xr_string_view Version)
{
	std::ostringstream Output;
	Output.imbue(std::locale::classic());
	Output << std::setprecision(std::numeric_limits<f32>::max_digits10);
	Output << "arena_annotations 1\nmap " << Map << ' ' << Version << ' ' << ArenaNavigation::AgentProfile << '\n';
	Output << "grid " << std::hex << Data.GridGuid[0] << ' ' << Data.GridGuid[1] << std::dec << ' ';
	Output.write(Data.GridHash.data(), Data.GridHash.size());
	Output << "\nbounds";
	WriteBounds(Output, Data.ArenaBounds);
	Output << '\n';
	for (const auto& Link : Data.Links)
	{
		Output << "link " << NameOf(Link.Kind, LinkNames) << ' ' << Link.Name << ' ' << NameOf(Link.Travel, DirectionNames) << ' '
			   << Link.Entry << ' ' << Link.Exit << ' ' << Link.Cost << '\n';
	}
	for (const auto& Area : Data.Areas)
	{
		Output << "area " << NameOf(Area.Kind, AreaNames) << ' ' << Area.Name;
		WriteBounds(Output, Area.Extent);
		for (u32 Node : Area.Nodes)
		{
			Output << ' ' << Node;
		}
		Output << '\n';
	}
	return std::move(Output).str();
}

const char* Describe(Error Code)
{
	switch (Code)
	{
		case Error::InvalidHeader:
			return "unsupported annotation header or version";
		case Error::InvalidIdentity:
			return "invalid map or grid identity";
		case Error::WrongMap:
			return "map or version does not match the selected arena";
		case Error::WrongGrid:
			return "grid GUID or SHA-256 does not match level.ai";
		case Error::UnsupportedProfile:
			return "unsupported capability profile";
		case Error::InvalidBounds:
			return "bounds must be a finite box with positive extent";
		case Error::InvalidRecord:
			return "invalid link or area record";
		case Error::InvalidDirection:
			return "direction does not match the action or its endpoints";
		case Error::UnsupportedAbility:
			return "traversal ability is unsupported by this profile";
		case Error::InvalidEndpoint:
			return "traversal endpoints must be distinct live nodes inside the arena bounds";
		case Error::InvalidCost:
			return "traversal cost must be finite and positive";
		case Error::DuplicateName:
			return "duplicate area name or ladder direction";
		case Error::AreaOutsideBounds:
			return "tactical area extends outside the arena bounds";
		case Error::InvalidAreaNode:
			return "invalid area node references or missing cover anchor";
		case Error::MissingLadderEvidence:
			return "semantic ladder and collision evidence are required";
		case Error::InvalidLanding:
			return "ladder landing validation failed";
		case Error::LimitExceeded:
			return "annotation source or record limit exceeded";
	}
	return "invalid annotation source";
}
} // namespace Multiplayer::ArenaAnnotations

