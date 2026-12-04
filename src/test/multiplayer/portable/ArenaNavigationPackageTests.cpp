#include "../../../xrGame/Multiplayer/ArenaStanceRoute.h"
#include "../../../xrGame/Multiplayer/ArenaMovement.h"

#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace ArenaNavigationPackageTests
{
using namespace Multiplayer::ArenaNavigation;
using Multiplayer::ArenaLadders::Record;
using Multiplayer::ArenaLadders::RouteResult;

static bool Expect(const char* Case, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Case);
	}
	return Passed;
}

struct Fixture
{
	Identity Expected{"arena", "1.0", AgentProfile, {{0x42, 0xab}, 8}, 2};
	std::map<xr_string_view, std::string> Effective{
		{"level.ai", "grid"}, {"level.cform", "descriptor"}, {"level_0.cform", "lower"}, {"level_1.cform", "upper"},
		{"level.game", "respawns"}, {"level.spawn", "clmbl#0"}, {"gamemtl.xr", "materials"}
	};
	std::vector<Record> Links;
	std::string Payload = "arena_ladders 1 42 ab\nclmbl#0 up 2 6 4\n";

	std::string Package(std::optional<Bytes> Stances = {}) const
	{
		std::string Text = Stances ? "arena_navlinks 3\n" : "arena_navlinks 2\n";
		Text += "map arena 1.0 stalker-v1\nparts 2\n";
		for (const auto Name : {"level.ai", "level.cform", "level_0.cform", "level_1.cform", "level.game", "level.spawn", "gamemtl.xr"})
		{
			const auto File = Effective.find(Name);
			Text += Name;
			Text += ' ';
			if (File == Effective.end())
			{
				Text += '-';
			}
			else
			{
				const auto Hash = Sha256(AsBytes(File->second));
				Text.append(Hash.data(), Hash.size());
			}
			Text += '\n';
		}
		if (Stances)
		{
			const auto Hash = Sha256(*Stances);
			Text += "level.navstance ";
			Text.append(Hash.data(), Hash.size());
			Text += '\n';
		}
		Text += "links " + std::to_string(Payload.size()) + " ";
		const auto Hash = Sha256(AsBytes(Payload));
		Text.append(Hash.data(), Hash.size());
		return Text + '\n' + Payload;
	}

	std::optional<StanceTable> PublishedStances;
	u32 StanceReads = 0;

	AssetDigest ReadDigest(xr_string_view Name) const
	{
		const auto File = Effective.find(Name);
		if (File == Effective.end())
		{
			return {};
		}
		if (File->second.empty())
		{
			return {AssetState::Unreadable};
		}
		return {AssetState::Present, Sha256(AsBytes(File->second))};
	}

	Result Open(xr_string_view Package, std::optional<Bytes> Stances = {})
	{
		return Validate(Package, Expected, Links, [&](xr_string_view Name) { return ReadDigest(Name); }, Stances);
	}

	Result OpenRoutes(xr_string_view Package, StanceAsset Asset)
	{
		return LoadRoutingPackage(Package, Expected, Links, PublishedStances,
			[&](xr_string_view Name) { return ReadDigest(Name); },
			[&]
			{
				++StanceReads;
				return Asset;
			});
	}
};

static bool AssetIdentity()
{
	Fixture Map;
	const auto Package = Map.Package();
	bool Ok = Expect("same effective map, profile, grid and assets publish the authored link",
		Map.Open(Package).Code == Status::Ready && Map.Links.size() == 1 &&
		Map.Links[0].Name == "clmbl#0" && Map.Links[0].Entry == 2 && Map.Links[0].Exit == 6);
	for (const auto Name : {"level.ai", "level.cform", "level_0.cform", "level_1.cform", "level.game", "level.spawn", "gamemtl.xr"})
	{
		Map.Effective[Name].push_back('!');
		const auto Error = Map.Open(Package);
		Ok &= Expect(Name, Error.Code == Status::StaleAsset && xr_string_view(Error.File.data()) == Name && Map.Links.empty());
		Map.Effective[Name].pop_back();
	}
	Map.Effective.erase("level.ai");
	const auto Missing = Map.Open(Package);
	Ok &= Expect("missing required VFS bytes identify level.ai", Missing.Code == Status::MissingAsset &&
		xr_string_view(Missing.File.data()) == "level.ai" && Map.Links.empty());
	Map.Effective["level.ai"] = "";
	Ok &= Expect("unreadable is distinct from an absent file", Map.Open(Package).Code == Status::UnreadableAsset);
	Map.Effective["level.ai"] = "grid";

	Map.Expected.Map = "arena_variant";
	Ok &= Expect("package for another map is rejected with the same bytes", Map.Open(Package).Code == Status::WrongMap);
	Map.Expected.Map = "arena";
	Map.Expected.Version = "2.0";
	Ok &= Expect("map version must also match", Map.Open(Package).Code == Status::WrongVersion);
	Map.Expected.Version = "1.0";
	Map.Expected.Agent = "stalker-v2";
	Ok &= Expect("changed agent capability profile invalidates package", Map.Open(Package).Code == Status::WrongAgent);
	Map.Expected.Agent = AgentProfile;
	Map.Expected.Grid.Guid[1] = 0xff;
	Ok &= Expect("same node IDs cannot attach to another grid GUID", Map.Open(Package).Code == Status::InvalidLinks);
	Map.Expected.Grid.Guid[1] = 0xab;
	Map.Expected.CollisionParts = 1;
	Ok &= Expect("split layout must match the effective descriptor", Map.Open(Package).Code == Status::InvalidPartCount);

	Map.Expected.CollisionParts = 2;
	Map.Effective.erase("level.spawn");
	const auto MissingSpawn = Map.Package();
	Ok &= Expect("typed ladder records need the spawn asset", Map.Open(MissingSpawn).Code == Status::MissingAsset);
	Map.Payload = "arena_ladders 1 42 ab\n";
	const auto WalkOnly = Map.Package();
	Ok &= Expect("walk-only maps explicitly declaring absent level.spawn are valid",
		Map.Open(WalkOnly).Code == Status::Ready && Map.Links.empty());
	Map.Effective["level.spawn"] = "spawn added by overlay";
	Ok &= Expect("unexpected VFS spawn override changes a walk-only bake", Map.Open(WalkOnly).Code == Status::StaleAsset);
	return Ok;
}

static bool Corruption()
{
	Fixture Map;
	const auto Valid = Map.Package();
	const auto Mutate = [&](xr_string_view Before, xr_string_view After)
	{
		auto Text = Valid;
		Text.replace(Text.find(Before), Before.size(), After);
		return Text;
	};
	bool Ok = Expect("bot-enabled load requires a package", Map.Open({}).Code == Status::MissingPackage);
	Ok &= Expect("version 1 source is distinct from the packaged format",
		Map.Open(Map.Payload).Code == Status::InvalidVersion);
	Ok &= Expect("oversized packages are rejected before processing", Map.Open(std::string(MaxPackageBytes + 1, 'a')).Code == Status::InvalidSize);
	Ok &= Expect("out-of-range collision part count cannot drive allocations",
		Map.Open(Mutate("parts 2", "parts 4294967295")).Code == Status::InvalidPartCount);
	Ok &= Expect("manifest cannot redirect file resolution", Map.Open(Mutate("level_0.cform", "../level.cform")).Code == Status::InvalidManifest);
	Ok &= Expect("duplicate manifest entries fail in schema order", Map.Open(Mutate("level_1.cform", "level_0.cform")).Code == Status::InvalidManifest);
	Ok &= Expect("truncated or appended payload bytes fail even after a valid package",
		Map.Open(Valid).Code == Status::Ready && Map.Open(xr_string_view(Valid).substr(0, Valid.size() - 1)).Code == Status::InvalidPayload &&
		Map.Links.empty() && Map.Open(Valid + "x").Code == Status::InvalidPayload);
	Ok &= Expect("payload length overflow fails before consuming the following bytes",
		Map.Open(Mutate("links " + std::to_string(Map.Payload.size()), "links 4294967296")).Code == Status::InvalidPayload);
	Ok &= Expect("required assets cannot be declared absent",
		Map.Open(Mutate("level.game " + std::string(Sha256(AsBytes("respawns")).data(), 64), "level.game -")).Code ==
			Status::InvalidManifest);
	Ok &= Expect("same-length payload mutation fails its digest",
		Map.Open(Mutate("up 2 6", "up 3 6")).Code == Status::InvalidPayload);
	Map.Payload = "arena_ladders 1 42 ab\nclmbl#0 up 2 8 4\n";
	const auto InvalidNode = Map.Package();
	Ok &= Expect("matching payload hash cannot authorize invalid native node IDs", Map.Open(InvalidNode).Code == Status::InvalidLinks);
	return Ok;
}

static bool StanceManifest()
{
	Fixture Map;
	Map.Payload = "arena_ladders 1 42 ab\nclmbl#0 up 1 3 4\n";
	// Header: ANST, version 1, two GUID words, node count. A record is one flag byte and four little-endian IDs.
	constexpr std::size_t Header = 28, Row = 17;
	xr_array<u8, Header + 8 * Row> Data{};
	std::ranges::fill(Data, 0xff);
	std::ranges::fill(xr_span(Data).first(Header), 0);
	std::ranges::copy(xr_string_view("ANST"), Data.begin());
	Data[4] = 1;
	Data[8] = 0x42;
	Data[16] = 0xab;
	Data[24] = 8;
	for (std::size_t Index = 0; Index < 8; ++Index)
	{
		Data[Header + Index * Row] = 0;
	}
	Data[Header + Row] = 2;
	Data[Header + 2 * Row] = 1;
	Data[Header + 3 * Row] = 2;
	const auto PutRightLink = [&](u32 Node, u32 Target)
	{
		const auto Offset = Header + Node * Row + 9;
		for (u32 Byte = 0; Byte < sizeof(Target); ++Byte)
		{
			Data[Offset + Byte] = u8(Target >> (Byte * 8));
		}
	};
	PutRightLink(1, 2);
	PutRightLink(2, 3);

	const auto Package = Map.Package(Bytes(Data));
	bool Ok = Expect("v3 validates the stance file and its ladder payload together",
		Map.Open(Package, Bytes(Data)).Code == Status::Ready && Map.Links.size() == 1);
	const auto Label = Package.find("level.navstance ");
	auto WrongName = Package;
	WrongName.replace(Label, sizeof("level.navstance") - 1, "other.navstance");
	Ok &= Expect("the stance manifest has a fixed file name",
		Map.Open(WrongName, Bytes(Data)).Code == Status::InvalidManifest);
	Map.Effective["level.ai"].push_back('!');
	Ok &= Expect("a different native grid cannot reuse the same stance package",
		Map.Open(Package, Bytes(Data)).Code == Status::StaleAsset);
	Map.Effective["level.ai"].pop_back();
	Ok &= Expect("validated stance bytes cannot accompany a v2 manifest",
		Map.Open(Map.Package(), Bytes(Data)).Code == Status::InvalidManifest);
	Ok &= Expect("a consumer without stance support fails closed", Map.Open(Package).Code == Status::UnsupportedStance &&
		Map.Links.empty());
	const auto Missing = Map.Open(Package, Bytes{});
	Ok &= Expect("omitting the bound sidecar fails", Missing.Code == Status::MissingAsset &&
		xr_string_view(Missing.File.data()) == "level.navstance");
	Data[Header + 2 * Row] = 2;
	const auto Stale = Map.Open(Package, Bytes(Data));
	Ok &= Expect("a valid but mutated stance record cannot reuse the original hash", Stale.Code == Status::StaleAsset &&
		xr_string_view(Stale.File.data()) == "level.navstance");
	Data[Header + 2 * Row] = 1;
	const auto Invalid = [&]
	{
		return Map.Open(Map.Package(Bytes(Data)), Bytes(Data)).Code == Status::InvalidStance && Map.Links.empty();
	};
	for (const std::size_t Offset : {std::size_t{0}, std::size_t{4}, std::size_t{8}, std::size_t{24}, Header + Row})
	{
		const u8 Previous = Data[Offset];
		Data[Offset] = 0x80;
		Ok &= Expect("even freshly hashed bytes must identify this grid and contain known flags", Invalid());
		Data[Offset] = Previous;
	}
	PutRightLink(1, 1);
	Ok &= Expect("a crouch link cannot target itself", Invalid());
	PutRightLink(1, 8);
	Ok &= Expect("a crouch link must target a native node", Invalid());
	PutRightLink(1, 4);
	Ok &= Expect("a crouch link must end at a crouch-capable node", Invalid());
	PutRightLink(1, 2);
	PutRightLink(0, 2);
	Ok &= Expect("a standing-only node cannot have a crouch link", Invalid());
	PutRightLink(0, 0xffffffffu);
	Map.Payload = "arena_ladders 1 42 ab\nclmbl#0 up 1 2 4\n";
	Ok &= Expect("a ladder requiring standing landings cannot target a crouch-only node",
		Map.Open(Map.Package(Bytes(Data)), Bytes(Data)).Code == Status::InvalidStanceLanding && Map.Links.empty());
	Map.Payload = "arena_ladders 1 42 ab\nclmbl#0 up 1 3 4\n";
	const auto Truncated = Bytes(Data).first(Data.size() - 1);
	Ok &= Expect("truncation fails even when the expected digest matches",
		Map.Open(Map.Package(Truncated), Truncated).Code == Status::InvalidStance);
	Map.Expected.Grid.Nodes = 5000;
	std::vector<StanceNode> Nodes(Map.Expected.Grid.Nodes);
	const auto LargeData = SerializeStances(Map.Expected.Grid.Guid, Nodes);
	const auto SmallManifest = Map.Package(Bytes(LargeData));
	Ok &= Expect("large stance grids keep their records outside the bounded manifest",
		LargeData.size() > MaxPackageBytes && SmallManifest.size() < MaxPackageBytes &&
		Map.Open(SmallManifest, Bytes(LargeData)).Code == Status::Ready);
	return Ok;
}

static bool StanceProfileBinding()
{
	using enum RoutePose;
	Fixture Map;
	Map.Payload = "arena_ladders 1 42 ab\n";
	const xr_array<StanceNode, 8> Nodes{};
	constexpr StanceProfile Baked{{.40f, 1.80f}, {.40f, 1.20f}};
	const auto Data = SerializeStances(Map.Expected.Grid.Guid, Nodes, Baked);
	const auto Package = Map.Package(Bytes(Data));
	bool Ok = Expect("v2 stance bytes carry all four bake dimensions beside the node records",
		Data.size() == 44 + 17 * Nodes.size() && Data[4] == 2 &&
		Map.OpenRoutes(Package, {AssetState::Present, Data}).Code == Status::Ready && Map.PublishedStances &&
		Map.PublishedStances->Profile() == Baked);
	constexpr RouteRequest Mixed{0, 7, Standing, Standing, true};
	constexpr NPCStance::Dimensions Stand{.70f, 1.80f, .80f}, Crouch{.80f, 1.20f, .80f};
	const NPCStance::BodyProfile Live{Stand, Crouch, NPCStance::CharacterShape(Stand)};
	const auto Profile = Map.PublishedStances ? Map.PublishedStances->Profile() : std::nullopt;
	const auto Bound = BindStanceRequest(Mixed, Profile, Live);
	Ok &= Expect("the shared width admits the actual wider crouch body and preserves route endpoints",
		Bound && Bound->CanCrouch && Bound->Start == 0 && Bound->Goal == 7 && Bound->GoalPose == Standing);
	constexpr StanceProfile Tight{{.40f, 1.75f}, {.40f, 1.15f}};
	const auto ActualFits = BindStanceRequest(Mixed, Tight, Live);
	Ok &= Expect("binding uses the wheel and head height of the actual collision shape", ActualFits && ActualFits->CanCrouch);
	auto FlatCrouch = Live;
	FlatCrouch.Crouching.Height = .80f;
	constexpr StanceProfile BelowWheel{{.40f, 1.75f}, {.40f, .79f}};
	const auto Short = BindStanceRequest(Mixed, BelowWheel, FlatCrouch);
	Ok &= Expect("the wheel diameter bounds the height of a short collision shape", Short && !Short->CanCrouch);
	auto Changed = Live;
	Changed.Crouching.Width = Changed.Crouching.Depth = .82f;
	const auto Fallback = BindStanceRequest(Mixed, Baked, Changed);
	Ok &= Expect("a wider configured crouch pose can fall back to the admitted standing route", Fallback && !Fallback->CanCrouch);
	Changed.Current = NPCStance::CharacterShape(Changed.Crouching);
	Ok &= Expect("an oversized live crouched body cannot start a route on standing-only fallback",
		!BindStanceRequest({0, 7, Crouching, Standing, true}, Baked, Changed));
	Changed.Current = Live.Current;
	Ok &= Expect("a crouch-only destination is refused when the crouch shape exceeds the envelope",
		!BindStanceRequest({0, 7, Standing, Crouching, true}, Baked, Changed));
	Changed = Live;
	Changed.Crouching.Height = 1.3f;
	const auto TallCrouch = BindStanceRequest(Mixed, Baked, Changed);
	Ok &= Expect("the crouch height limit applies independently of width", TallCrouch && !TallCrouch->CanCrouch);

	Changed = Live;
	Changed.Standing = {.90f, 1.90f, .90f};
	Changed.Current = NPCStance::CharacterShape(Changed.Standing);
	Ok &= Expect("a live standing body outside the baked profile cannot use its native standing links",
		!BindStanceRequest({0, 7}, Baked, Changed));
	Changed = Live;
	Changed.Current = NPCStance::CharacterShape({.72f, 1.80f, .72f});
	Ok &= Expect("a live body with different dimensions cannot claim the configured standing pose",
		!BindStanceRequest(Mixed, Baked, Changed));
	Changed.Current = NPCStance::CharacterShape(Crouch);
	Ok &= Expect("a crouched start needs a matching live body and an enabled crouch consumer",
		BindStanceRequest({0, 7, Crouching, Standing, true}, Baked, Changed).has_value() &&
		!BindStanceRequest({0, 7, Crouching}, Baked, Changed) &&
		!BindStanceRequest({0, 7, Crouching, Standing, true}, Baked, Live));
	Ok &= Expect("profile binding requires a live NPC collision body", !BindStanceRequest(Mixed, Baked, std::nullopt));
	const auto Legacy = BindStanceRequest(Mixed, std::nullopt, Live);
	Ok &= Expect("profile-less packages stay usable for standing routes only", Legacy && !Legacy->CanCrouch);
	Ok &= Expect("an explicit standing-only request never gains crouch behavior",
		BindStanceRequest({0, 7}, Baked, Live) && !BindStanceRequest({0, 7}, Baked, Live)->CanCrouch);

	if (Data.size() == 44 + 17 * Nodes.size())
	{
		auto ChangedBytes = Data;
		ChangedBytes[32] ^= 1;
		Ok &= Expect("the package hash covers the standing envelope",
			Map.OpenRoutes(Package, {AssetState::Present, ChangedBytes}).Code == Status::StaleAsset && !Map.PublishedStances);
		const auto Denies = [&](Bytes Invalid)
		{
			return Map.OpenRoutes(Map.Package(Invalid), {AssetState::Present, Invalid}).Code == Status::InvalidStance &&
				!Map.PublishedStances && Map.Links.empty();
		};
		constexpr StanceProfile TooWide{{.40f, 1.80f}, {.41f, 1.20f}};
		ChangedBytes = SerializeStances(Map.Expected.Grid.Guid, Nodes, TooWide);
		Ok &= Expect("a freshly hashed non-nested profile cannot be loaded", Denies(ChangedBytes));
		constexpr StanceProfile Nonfinite{{.40f, 1.80f}, {.40f, std::numeric_limits<f32>::quiet_NaN()}};
		ChangedBytes = SerializeStances(Map.Expected.Grid.Guid, Nodes, Nonfinite);
		Ok &= Expect("a nonfinite profile cannot enter the runtime table", Denies(ChangedBytes));
		ChangedBytes = Data;
		ChangedBytes.erase(ChangedBytes.begin() + 28, ChangedBytes.begin() + 44);
		Ok &= Expect("a profiled header with the legacy record size cannot load", Denies(ChangedBytes));
	}
	const auto OldBytes = SerializeStances(Map.Expected.Grid.Guid, Nodes);
	Ok &= Expect("loading an older stance attachment keeps its records and leaves the profile absent",
		Map.OpenRoutes(Map.Package(Bytes(OldBytes)), {AssetState::Present, OldBytes}).Code == Status::Ready &&
		Map.PublishedStances && !Map.PublishedStances->Profile());
	return Ok;
}

static bool StanceRouting()
{
	Fixture Map;
	Map.Payload = "arena_ladders 1 42 ab\nclmbl#0 up 4 7 2\n";
	xr_array<StanceNode, 8> Nodes{};
	Nodes[1].Pose = Nodes[3].Pose = Stance::Both;
	Nodes[2].Pose = Stance::Crouching;
	Nodes[1].Links[2] = 2;
	Nodes[2].Links[2] = 3;
	constexpr StanceProfile Baked{{.40f, 1.80f}, {.40f, 1.20f}};
	const auto Data = SerializeStances(Map.Expected.Grid.Guid, Nodes, Baked);
	const StanceAsset Sidecar{AssetState::Present, Data};
	const auto Package = Map.Package(Bytes(Data));
	bool Ok = Expect("legacy loading keeps its ladder and skips the stance file",
		Map.OpenRoutes(Map.Package(), Sidecar).Code == Status::Ready && !Map.PublishedStances &&
		Map.Links.size() == 1 && Map.StanceReads == 0);
	Ok &= Expect("v3 runtime loading publishes both validated attachments",
		Map.OpenRoutes(Package, Sidecar).Code == Status::Ready && Map.PublishedStances &&
		Map.PublishedStances->AllowsStanding(1) && !Map.PublishedStances->AllowsStanding(2) &&
		Map.Links.size() == 1 && Map.StanceReads == 1);
	Map.Effective["level.ai"].push_back('!');
	Ok &= Expect("a stale native grid fails before opening its stance asset",
		Map.OpenRoutes(Package, Sidecar).Code == Status::StaleAsset && Map.StanceReads == 1 &&
		!Map.PublishedStances && Map.Links.empty());
	Map.Effective["level.ai"].pop_back();
	Ok &= Expect("a good load restores the current publication",
		Map.OpenRoutes(Package, Sidecar).Code == Status::Ready && Map.PublishedStances);
	Ok &= Expect("a missing v3 stance asset clears a previous publication",
		Map.OpenRoutes(Package, {}).Code == Status::MissingAsset && !Map.PublishedStances && Map.Links.empty());
	Ok &= Expect("an unreadable stance asset has its own diagnostic",
		Map.OpenRoutes(Package, {AssetState::Unreadable}).Code == Status::UnreadableAsset);
	auto Changed = Data;
	Changed[28] = 2;
	Ok &= Expect("a stale v3 stance asset does not publish ladders or stance data",
		Map.OpenRoutes(Package, {AssetState::Present, Changed}).Code == Status::StaleAsset &&
		!Map.PublishedStances && Map.Links.empty());
	Ok &= Expect("freshly hashed truncated stance data still fails",
		Map.OpenRoutes(Map.Package(Bytes(Data).first(28)), {AssetState::Present, Bytes(Data).first(28)}).Code == Status::InvalidStance &&
		!Map.PublishedStances && Map.Links.empty());
	Ok &= Expect("a failed ladder payload clears the stance table too",
		Map.OpenRoutes(Package.substr(0, Package.size() - 1), Sidecar).Code == Status::InvalidPayload &&
		!Map.PublishedStances && Map.Links.empty());
	const bool Loaded = Map.OpenRoutes(Package, Sidecar).Code == Status::Ready && Map.PublishedStances;
	Ok &= Expect("reloading a valid package restores stance data", Loaded);
	// Keep the planner checks independent of a loader regression.
	const auto Table = Loaded ? Map.PublishedStances : StanceTable::Read(Data, Map.Expected.Grid);
	if (!Table)
	{
		return false;
	}
	if (!Loaded)
	{
		Map.Links = {{"clmbl#0", Multiplayer::ArenaLadders::Direction::Up, 4, 7, 2.f}};
	}

	constexpr u32 None = NoCrouchLink;
	constexpr xr_array<xr_array<u32, 4>, 8> Native{{
		{None, None, 1, 6}, {0, None, 2, None}, {None, None, None, None}, {None, None, 4, None},
		{3, None, None, None}, {None, None, None, None}, {0, None, 7, None}, {6, None, None, None}
	}};
	std::vector<RouteStep> Path;
	bool LadderAvailable = true;
	f32 ChangeCost = 1.f;
	u32 Blocked = None;
	Multiplayer::ArenaMovement::Recovery Recovery;
	Recovery.SetRoute(1, 7);
	NPCStance::BodyProfile Body{{.70f, 1.80f, .70f}, {.80f, 1.20f, .80f}, {}};
	const auto Find = [&](RouteRequest Request, u32 Budget = 32, bool Legacy = false)
	{
		Body.Current = NPCStance::CharacterShape(Request.StartPose == RoutePose::Standing ? Body.Standing : Body.Crouching);
		const auto Bound = BindStanceRequest(Request, Legacy ? std::nullopt : Table->Profile(), Body);
		if (!Bound)
		{
			Path.clear();
			return RouteResult::Unreachable;
		}
		return FindStanceRoute(Legacy ? nullptr : &*Table, *Bound, Budget, Path, ChangeCost,
			[&](u32 From, u8 Slot) { return Native[From][Slot]; },
			[&](u32 From, u32 To) -> std::optional<f32>
			{
				if (To >= Native.size() || To == Blocked)
				{
					return {};
				}
				return From == 6 || To == 6 ? 8.f : 1.f;
			},
			[&](u32 From, auto Visit)
			{
				for (const auto& Link : Map.Links)
				{
					if (LadderAvailable && Link.Entry == From && Link.Exit != Blocked)
					{
						Visit(Link.Exit, 0, Link.Cost);
					}
				}
			}, [](u32) { return 0.f; },
			[&](u32 Node, RoutePose Target) { return !Recovery.AvoidsStance(600, Node, Target); });
	};
	using enum RoutePose;
	using enum RouteAction;
	const RouteRequest Mixed{0, 7, Standing, Standing, true};
	const std::vector<RouteStep> MixedPath{
		{0}, {1, Standing, Walk}, {1, Crouching, Crouch}, {2, Crouching, Walk}, {3, Crouching, Walk},
		{3, Standing, Stand}, {4, Standing, Walk}, {7, Standing, Ladder, 0}
	};
	const std::vector<RouteStep> StandingPath{{0}, {6, Standing, Walk}, {7, Standing, Walk}};
	Ok &= Expect("the cheaper route preserves both stationary transitions and the ladder action",
		Find(Mixed) == RouteResult::Found && Path == MixedPath);
	Recovery.Reject(100, Multiplayer::ArenaMovement::Segment::Stance(3, Standing));
	Ok &= Expect("a blocked stand on the shortcut selects the standing detour",
		Find(Mixed) == RouteResult::Found && Path == StandingPath);
	Ok &= Expect("a blocked stand cannot implicitly stand a crouched body at its goal",
		Find({2, 3, Crouching, Standing, true}) == RouteResult::Unreachable && Path.empty());
	Recovery.SetRoute(1, 8);
	ChangeCost = 9.f;
	Ok &= Expect("a capable caller takes the standing detour when transitions cost more",
		Find(Mixed) == RouteResult::Found && Path == StandingPath);
	ChangeCost = 1.f;
	Ok &= Expect("the standing-only motor gets the standing detour", Find({0, 7}) == RouteResult::Found && Path == StandingPath);
	Body.Crouching.Width = Body.Crouching.Depth = .82f;
	Ok &= Expect("the loaded profile prevents the wider crouch body from taking its shortcut",
		Find(Mixed) == RouteResult::Found && Path == StandingPath);
	Body.Crouching.Width = Body.Crouching.Depth = .80f;
	Ok &= Expect("a controller without crouch support cannot request a crouched start",
		Find({2, 3, Crouching}) == RouteResult::Unreachable && Path.empty());
	Ok &= Expect("a v2 graph offers no crouch transitions even to a capable controller",
		Find({1, 1, Standing, Crouching, true}, 32, true) == RouteResult::Unreachable && Path.empty());
	Ok &= Expect("a native link into a crouch-only node cannot become a standing route",
		Find({0, 2}) == RouteResult::Unreachable && Path.empty());
	Ok &= Expect("legacy packages retain native walking and ladders",
		Find({4, 7}, 32, true) == RouteResult::Found && Path == std::vector<RouteStep>{{4}, {7, Standing, Ladder, 0}});
	Ok &= Expect("a crouch-only goal is reachable in crouch pose",
		Find({0, 2, Standing, {}, true}) == RouteResult::Found && Path.back() == RouteStep{2, Crouching, Walk});
	Ok &= Expect("an incompatible start or requested finish pose fails",
		Find({2, 3, Standing, {}, true}) == RouteResult::Unreachable && Path.empty() &&
		Find({1, 2, Standing, Standing, true}) == RouteResult::Unreachable && Path.empty());
	Ok &= Expect("a crouched start follows only its directed crouch link",
		Find({2, 3, Crouching, Crouching, true}) == RouteResult::Found &&
		Path == std::vector<RouteStep>{{2, Crouching}, {3, Crouching, Walk}});
	// The ladder would offer a longer round trip through the standing detour.
	LadderAvailable = false;
	Ok &= Expect("a directed crouch link cannot be used in reverse",
		Find({3, 2, Crouching, Crouching, true}) == RouteResult::Unreachable && Path.empty());
	LadderAvailable = true;
	Ok &= Expect("a finish pose can require a transition at the same vertex",
		Find({1, 1, Crouching, Standing, true}) == RouteResult::Found &&
		Path == std::vector<RouteStep>{{1, Crouching}, {1, Standing, Stand}});
	Blocked = 2;
	Ok &= Expect("the walk restrictions also apply to crouch edges",
		Find(Mixed) == RouteResult::Found && Path == StandingPath);
	Blocked = None;
	LadderAvailable = false;
	Ok &= Expect("an unavailable ladder is skipped after stance transitions",
		Find(Mixed) == RouteResult::Found && Path == StandingPath);
	Ok &= Expect("a start that already satisfies the goal emits a start step",
		Find({2, 2, Crouching, {}, true}, 1) == RouteResult::Found && Path == std::vector<RouteStep>{{2, Crouching}});
	Ok &= Expect("the shared search budget includes both poses at one node and clears failed output",
		Find({1, 1, Crouching, Standing, true}, 1) == RouteResult::BudgetExceeded && Path.empty());
	return Ok;
}

static bool NativeMetadata()
{
	xr_array<u8, 40> Descriptor{};
	Descriptor[0] = 4;
	bool Ok = Expect("vanilla collision has no sibling parts", ReadCollisionParts(xr_span(Descriptor).first(36)) == 0);
	Descriptor[0] = 5;
	Descriptor[36] = 2;
	Ok &= Expect("split layout reads its little-endian count", ReadCollisionParts(Descriptor) == 2);
	Ok &= Expect("truncated split descriptor cannot expose parts", !ReadCollisionParts(xr_span(Descriptor).first(39)));
	Descriptor[37] = 4;
	Ok &= Expect("split count is bounded", !ReadCollisionParts(Descriptor));

	xr_array<u8, 56 + 24> Grid{};
	Grid[0] = 11;
	Grid[4] = 1;
	Grid[14] = Grid[10] = 0x80;
	Grid[15] = Grid[11] = 0x3f;
	Grid[40] = 0x42;
	Grid[48] = 0xab;
	const auto Identity = ReadGridIdentity(Grid);
	Ok &= Expect("native grid header exposes real node count and GUID", Identity && Identity->Nodes == 1 &&
		Identity->Guid == xr_array<u64, 2>{0x42, 0xab});
	Grid[0] = 12;
	Ok &= Expect("unknown native level.ai versions are rejected", !ReadGridIdentity(Grid));
	Grid[0] = 11;
	Grid[4] = 2;
	Ok &= Expect("a native node count cannot exceed the asset size", !ReadGridIdentity(Grid));
	const auto Hash = Sha256(AsBytes("abc"));
	Ok &= Expect("SHA-256 matches standard tooling",
		xr_string_view(Hash.data(), Hash.size()) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	return Ok;
}

bool Run()
{
	const bool Identity = AssetIdentity();
	const bool Package = Corruption();
	const bool Native = NativeMetadata();
	const bool Stance = StanceManifest();
	const bool Routing = StanceRouting();
	const bool Profile = StanceProfileBinding();
	if (Identity && Package && Native && Stance && Routing && Profile)
	{
		std::puts("Arena navigation package checks passed");
		return true;
	}
	return false;
}
}
