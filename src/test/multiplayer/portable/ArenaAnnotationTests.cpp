#include "../../../utils/ArenaNavPack/Annotations.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace ArenaAnnotationTests
{
using namespace Multiplayer::ArenaAnnotations;
namespace Geometry = Multiplayer::ArenaLadders;
namespace LadderBake = Multiplayer::ArenaLadders::Bake;
using LadderBake::CandidateStatus;
using LadderBake::Triangle;

constexpr xr_string_view GridHash = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
constexpr xr_string_view Header = "arena_annotations 1\nmap w1_arena 1.0 stalker-v1\n"
								  "grid 42 ab 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
								  "bounds -2 -1 -3 5 6 3\n";
constexpr xr_string_view Up = "link ladder clmbl#0 up 0 1 4.5\n";
constexpr xr_string_view Down = "link ladder clmbl#0 down 1 0 4.5\n";
constexpr WalkNode Nodes[]{{{.7f, 0, 0}, true, true}, {{.7f, 4, 0}, true, true}, {{.9f, 0, 0}, true, true}, {{.9f, 4, 0}, true, true}, {{6, 0, 0}, true, true}};
constexpr Triangle Floor0{{{{-2, 0, -3}, {-2, 0, 3}, {5, 0, 0}}}};
constexpr Triangle Floor4{{{{-2, 4, -3}, {-2, 4, 3}, {5, 4, 0}}}};
constexpr Triangle Blocker{{{{.5f, .25f, -1}, {.5f, 2.f, 0}, {.5f, .25f, 1}}}};

static Identity ExpectedIdentity()
{
	Identity Result{"w1_arena", "1.0", {0x42, 0xab}, {}};
	std::ranges::copy(GridHash, Result.GridHash.begin());
	return Result;
}

static bool Expect(bool IsPassed, const char* Description)
{
	if (!IsPassed)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return IsPassed;
}

static std::string Replace(xr_string_view Original, xr_string_view Found, xr_string_view Value)
{
	std::string Copy(Original);
	Copy.replace(Copy.find(Found), Found.size(), Value);
	return Copy;
}

static const auto AcceptPairLambda = [](xr_string_view, const WalkNode&, const WalkNode&)
{ return CandidateStatus::Ready; };

static bool CheckValid()
{
	std::string Text(Header);
	Text += Up;
	Text += Down;
	Text += "area cover low_cover -1 -0.5 -1 1 0.5 1 0 2\n"
			"area avoid high_risk -1 3 -1 1 5 1 1\n"
			"area arena central -2 -1 -3 5 6 3\n";
	u32 Visits = 0;
	const auto Result = Validate(Text, ExpectedIdentity(), Nodes, [&](xr_string_view Name, const WalkNode& Lower, const WalkNode& Upper)
								 {
		++Visits;
		return Name == "clmbl#0" && &Lower == &Nodes[0] && &Upper == &Nodes[1] ? CandidateStatus::Ready : CandidateStatus::Incompatible; });
	if (!Expect(Result && Result->Links.size() == 2 && Result->Areas.size() == 3 && Visits == 2, "A complete valid source verifies both ordered ladder pairs and returns every area."))
	{
		return false;
	}
	const auto Identity = ExpectedIdentity();
	bool Passed = Expect(Result->GridGuid == Identity.GridGuid && Result->GridHash == Identity.GridHash, "Verified annotations retain the exact source identity for subsequent remapping.");
	Passed &= Expect(Result->Links[0].Kind == LinkKind::Ladder && Result->Links[0].Travel == Direction::Up && Result->Links[1].Travel == Direction::Down && Result->Links[1].Entry == 1 && Result->Links[1].Exit == 0 && Result->Links[0].Cost == 4.5f, "The two directions retain their kind, authored node IDs and cost.");
	Passed &= Expect(Result->Areas[0].Kind == AreaKind::Cover && Result->Areas[0].Nodes == std::vector<u32>{0, 2} && Result->Areas[1].Kind == AreaKind::Avoid && Result->Areas[2].Kind == AreaKind::Arena && Result->Areas[2].Nodes.empty(), "Cover anchors and typed avoid and arena regions are preserved independently.");
	return Passed;
}

static bool CheckSerialize()
{
	std::string Text(Header);
	Text += "link ladder clmbl#0 up 0 1 4.50000048\n"
			"area cover low_cover -1 -0.5 -1 1 0.5 1 0 2\n"
			"area avoid risk -1 3 -1 1 5 1 1\n"
			"area arena central -2 -1 -3 5 6 3\n";
	const auto Identity = ExpectedIdentity();
	const auto Authored = Validate(Text, Identity, Nodes, AcceptPairLambda);
	if (!Expect(Authored.has_value(), "The canonical export fixture starts with valid source annotations."))
	{
		return false;
	}
	const auto Serialized = Serialize(*Authored, Identity.Map, Identity.Version);
	const auto Result = Validate(Serialized, Identity, Nodes, AcceptPairLambda);
	return Expect(Result && Result->Links.size() == 1 && Result->Areas.size() == 3 && Result->Links[0].Name == "clmbl#0" && Result->Links[0].Travel == Direction::Up && Result->Links[0].Cost == Authored->Links[0].Cost && Result->Areas[0].Nodes == std::vector<u32>{0, 2} && Result->Areas[1].Nodes == std::vector<u32>{1} && Result->Areas[2].Nodes.empty(), "Canonical export preserves exact float cost, authored direction and all tactical area anchors.");
}

static bool CheckRejections()
{
	struct HeaderCase
	{
		xr_string_view From;
		xr_string_view To;
		Error Code;
		u32 Line;
	};
	constexpr HeaderCase Headers[]{
		{"annotations 1", "annotations 2", Error::InvalidHeader, 1},
		{"map w1_arena", "map other", Error::WrongMap, 2},
		{"1.0 stalker-v1", "2.0 stalker-v1", Error::WrongMap, 2},
		{"stalker-v1", "human-v1", Error::UnsupportedProfile, 2},
		{"grid 42 ab", "grid 42 ac", Error::WrongGrid, 3},
		{"0123456789abcdef", "1123456789abcdef", Error::WrongGrid, 3},
		{"0123456789abcdef", "g123456789abcdef", Error::InvalidIdentity, 3},
		{"-2 -1 -3 5 6 3", "-2 -1 -3 5 -1 3", Error::InvalidBounds, 4},
		{"-2 -1 -3 5 6 3", "nan -1 -3 5 6 3", Error::InvalidBounds, 4},
	};
	bool Passed = true;
	for (const auto& Case : Headers)
	{
		const auto Result = Validate(Replace(Header, Case.From, Case.To), ExpectedIdentity(), Nodes, AcceptPairLambda);
		Passed &= Expect(!Result && Result.error().Code == Case.Code && Result.error().Line == Case.Line, "Headers fail at the specific schema, identity or bounds field.");
	}
	struct RecordCase
	{
		xr_string_view Record;
		Error Code;
	};
	constexpr RecordCase Cases[]{
		{"link ladder clmbl#0 north 0 1 4.5", Error::InvalidDirection},
		{"link ladder clmbl#0 up 1 0 4.5", Error::InvalidDirection},
		{"link ladder clmbl#0 up 0 2 4.5", Error::InvalidDirection},
		{"link ladder clmbl#0 up 1 1 4.5", Error::InvalidEndpoint},
		{"link ladder clmbl#0 up 0 8 4.5", Error::InvalidEndpoint},
		{"link ladder clmbl#0 down 1 4 4.5", Error::InvalidEndpoint},
		{"link ladder clmbl#0 up 0 1 inf", Error::InvalidCost},
		{"link ladder clmbl#0 up 0 1 0", Error::InvalidCost},
		{"link ladder clmbl#0 up 0 1 1 extra", Error::InvalidRecord},
		{"link jump hop forward 0 2 1", Error::UnsupportedAbility},
		{"link drop ledge down 1 0 1", Error::UnsupportedAbility},
		{"link door door0 forward 0 2 1", Error::UnsupportedAbility},
		{"area flank flank0 0 0 0 1 1 1", Error::InvalidRecord},
		{"area arena over 0 0 0 5.1 1 1", Error::AreaOutsideBounds},
		{"area avoid inverted 0 0 0 -1 1 1", Error::InvalidBounds},
		{"area cover empty 0 -1 -1 1 1 1", Error::InvalidAreaNode},
		{"area cover deleted 0 -1 -1 1 1 1 99", Error::InvalidAreaNode},
		{"area cover wrong_floor 0 -1 -1 1 1 1 1", Error::InvalidAreaNode},
		{"area cover repeated 0 -1 -1 1 1 1 0 0", Error::InvalidAreaNode},
	};
	for (const auto& Case : Cases)
	{
		const auto Result = Validate(std::string(Header).append(Case.Record), ExpectedIdentity(), Nodes, AcceptPairLambda);
		Passed &= Expect(!Result && Result.error().Code == Case.Code && Result.error().Line == 5, "Invalid traversal and tactical records must identify the offending line.");
	}
	const auto Missing = Validate(std::string(Header).append(Up), ExpectedIdentity(), Nodes);
	Passed &= Expect(!Missing && Missing.error().Code == Error::MissingLadderEvidence, "An authored climb cannot pass without static and semantic evidence.");
	const auto Duplicate = Validate(std::string(Header).append(Up).append(Up), ExpectedIdentity(), Nodes, AcceptPairLambda);
	Passed &= Expect(!Duplicate && Duplicate.error().Code == Error::DuplicateName && Duplicate.error().Line == 6, "A ladder name can appear once per direction.");
	const auto AreaDuplicate = Validate(std::string(Header).append("area avoid same 0 0 0 1 1 1\narea arena same 0 0 0 1 1 1\n"), ExpectedIdentity(), Nodes);
	Passed &= Expect(!AreaDuplicate && AreaDuplicate.error().Code == Error::DuplicateName && AreaDuplicate.error().Line == 6, "Area names are unique across tactical kinds.");
	return Passed;
}

static bool CheckGeometry()
{
	const auto Shape = Geometry::BuildGeometry({0, 2, 0}, Geometry::SpawnBasis({}), {0.f, 2.f, .45f});
	const LadderBake::Ladder Ladders[]{{"clmbl#0", {}, Shape, true}, {"clmbl#0", {}, Shape, false}};
	const LadderBake::Ladder DuplicatedLadders[]{Ladders[0], Ladders[0]};
	const Triangle Floors[]{Floor0, Floor4};
	const Triangle Blocked[]{Floor0, Floor4, Blocker};
	bool Passed = Expect(LadderBake::CheckAuthoredLadder("clmbl#0", Nodes[0], Nodes[1], Ladders, Floors) == CandidateStatus::Ready && LadderBake::CheckAuthoredLadder("clmbl#0", Nodes[2], Nodes[3], Ladders, Floors) == CandidateStatus::Ready, "The exact authored pair can use a valid alternate landing instead of the automatic preferred node.");
	const auto WithWall = Validate(std::string(Header).append(Up), ExpectedIdentity(), Nodes, [&](xr_string_view Name, const WalkNode& Lower, const WalkNode& Upper)
								   { return LadderBake::CheckAuthoredLadder(Name, Lower, Upper, Ladders, Blocked); });
	Passed &= Expect(!WithWall && WithWall.error().Code == Error::InvalidLanding && WithWall.error().Landing == CandidateStatus::BlockedLower, "A wall crossing the authored approach rejects the link and identifies the blocked landing.");
	Passed &= Expect(LadderBake::CheckAuthoredLadder("clmbl#0", Nodes[0], Nodes[1], Ladders, {Floors, 1}) == CandidateStatus::BlockedUpper, "An unsupported dismount fails even when both endpoint IDs exist in the grid.");
	Passed &= Expect(LadderBake::CheckAuthoredLadder("clmbl#0", Nodes[4], Nodes[1], Ladders, Floors) != CandidateStatus::Ready && LadderBake::CheckAuthoredLadder("unknown", Nodes[0], Nodes[1], Ladders, Floors) != CandidateStatus::Ready && LadderBake::CheckAuthoredLadder("clmbl#0", Nodes[0], Nodes[1], {Ladders + 1, 1}, Floors) != CandidateStatus::Ready, "A remote node and missing or mode-disabled semantic objects cannot authorize a ladder.");
	Passed &= Expect(LadderBake::CheckAuthoredLadder("clmbl#0", Nodes[0], Nodes[1], DuplicatedLadders, Floors) == CandidateStatus::DuplicateName, "Distinct active spawn records with the same ladder name are ambiguous.");
	return Passed;
}

static bool CheckLimitsAndEvidenceOrder()
{
	bool Passed = Expect(Validate(Header, ExpectedIdentity(), Nodes).has_value(), "An explicit empty source needs no ladder evidence.");
	std::string WindowsText;
	for (char Byte : Header)
	{
		if (Byte == '\n')
		{
			WindowsText += '\r';
		}
		WindowsText += Byte;
	}
	WindowsText += "\r\narea avoid risk 0 0 0 1 1 1\r\n";
	const auto Windows = Validate(WindowsText, ExpectedIdentity(), Nodes);
	Passed &= Expect(Windows && Windows->Areas.size() == 1 && Windows->Areas[0].Name == "risk", "Windows line endings and blank record lines preserve the schema.");
	const auto Oversized = Validate(std::string(65537, ' '), ExpectedIdentity(), Nodes);
	Passed &= Expect(!Oversized && Oversized.error().Code == Error::LimitExceeded, "The reader rejects an oversized source before parsing.");
	std::string Text(Header);
	for (u32 Index = 0; Index < 129; ++Index)
	{
		Text += "area avoid region" + std::to_string(Index) + " 0 0 0 1 1 1\n";
	}
	const auto TooManyAreas = Validate(Text, ExpectedIdentity(), Nodes);
	Passed &= Expect(!TooManyAreas && TooManyAreas.error().Code == Error::LimitExceeded && TooManyAreas.error().Line == 133, "The tactical area limit identifies the first excess record.");
	std::vector<WalkNode> AreaNodes(257, Nodes[0]);
	Text = std::string(Header).append("area cover large 0 -1 -1 1 1 1");
	for (u32 Index = 0; Index < 257; ++Index)
	{
		Text += " " + std::to_string(Index);
	}
	const auto TooManyNodes = Validate(Text, ExpectedIdentity(), AreaNodes);
	Passed &= Expect(!TooManyNodes && TooManyNodes.error().Code == Error::LimitExceeded && TooManyNodes.error().Line == 5, "A tactical area has an independent limit for anchored nodes.");

	u32 Visits = 0;
	Text = std::string(Header).append(Up).append("\narea cover invalid 0 -1 -1 1 1 1 99\n");
	const auto Rejected = Validate(Text, ExpectedIdentity(), Nodes, [&](xr_string_view, const WalkNode&, const WalkNode&)
								   {
		++Visits;
		return CandidateStatus::Ready; });
	Passed &= Expect(!Rejected && Rejected.error().Code == Error::InvalidAreaNode && Rejected.error().Line == 7 && Visits == 0, "The whole source must pass structural checks before loading ladder evidence.");
	return Passed;
}

bool Run()
{
	bool Passed = CheckValid();
	Passed &= CheckSerialize();
	Passed &= CheckRejections();
	Passed &= CheckGeometry();
	Passed &= CheckLimitsAndEvidenceOrder();
	if (Passed)
	{
		std::puts("Arena annotation checks passed");
	}
	return Passed;
}
} // namespace ArenaAnnotationTests

