#include "Annotations.h"
#include "LadderBake.h"
#include "CFormReader.h"
#include "CoverBake.h"
#include "NativeGridWriter.h"
#include "WalkGrid.h"
#include "WalkGridGenerator.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;

using namespace Multiplayer::ArenaNavigation;
using Multiplayer::ArenaLadders::Record;
using Multiplayer::ArenaLadders::Detail::Number;
using Multiplayer::ArenaLadders::Detail::Token;
namespace LadderBake = Multiplayer::ArenaLadders::Bake;
namespace CollisionReader = Multiplayer::ArenaCollision;
namespace WalkGrid = Multiplayer::ArenaWalkGrid;
namespace CoverBake = Multiplayer::ArenaCover;
namespace Annotations = Multiplayer::ArenaAnnotations;
using AssetMap = std::map<std::string, AssetDigest, std::less<>>;

std::vector<u8> ReadFile(const fs::path& Path, std::size_t Limit = std::numeric_limits<std::size_t>::max())
{
	std::ifstream Input(Path, std::ios::binary | std::ios::ate);
	const auto Size = Input.tellg();
	if (Size <= 0 || static_cast<u64>(Size) > Limit || Size > std::numeric_limits<std::streamsize>::max())
	{
		throw std::runtime_error("missing, empty or oversized input: " + Path.string());
	}
	std::vector<u8> Data(static_cast<std::size_t>(Size));
	Input.seekg(0);
	if (!Input.read(reinterpret_cast<char*>(Data.data()), std::streamsize(Size)))
	{
		throw std::runtime_error("unable to read input: " + Path.string());
	}
	return Data;
}

WalkGrid::Grid ReadWalkGrid(Bytes Data)
{
	auto Grid = WalkGrid::Grid::Read(Data);
	if (!Grid)
	{
		const auto& Problem = Grid.error();
		if (Problem.Code == WalkGrid::ImportError::InvalidNodePosition)
		{
			throw std::runtime_error("level.ai: invalid position or cell order at node " + std::to_string(Problem.Node));
		}
		throw std::runtime_error("level.ai: invalid native grid header or record size");
	}
	return std::move(*Grid);
}

std::vector<LadderBake::Ladder> ReadLadders(Bytes Spawn)
{
	std::vector<LadderBake::Ladder> Ladders;
	const auto Spawns = LadderBake::ReadSpawn(Spawn, Ladders);
	if (Spawns != LadderBake::SpawnStatus::Ready)
	{
		throw std::runtime_error(Spawns == LadderBake::SpawnStatus::Unsupported ?
			"level.spawn: unsupported chunk or climbable spawn format" : "level.spawn: invalid chunk or climbable packet");
	}
	return Ladders;
}

std::vector<CollisionReader::Triangle> ReadCollision(const fs::path& Directory, Bytes Collision, AssetMap* Assets = nullptr)
{
	auto Triangles = CollisionReader::ReadCForm(Collision, [&](u32 Part)
	{
		const auto Name = CollisionPartName(Part);
		auto Bytes = ReadFile(Directory / Name.data());
		if (Assets)
		{
			Assets->emplace(Name.data(), AssetDigest{AssetState::Present, Sha256(Bytes)});
		}
		return Bytes;
	});
	if (!Triangles)
	{
		const auto& Problem = Triangles.error();
		const std::string File = Problem.Part ? CollisionPartName(*Problem.Part).data() : "level.cform";
		throw std::runtime_error(File + ": " + CollisionReader::Describe(Problem.Code));
	}

	return std::move(*Triangles);
}

struct GridAsset
{
	GridIdentity Identity;
	Digest Hash;
};

class MapAssets
{
public:
	explicit MapAssets(const fs::path& Directory) : Directory(Directory) {}

	std::vector<u8> Read(xr_string_view Name, const fs::path& Path)
	{
		auto Data = ReadFile(Path);
		Digests.emplace(Name, AssetDigest{AssetState::Present, Sha256(Data)});
		return Data;
	}

	Bytes Collision()
	{
		if (Descriptor.empty())
		{
			Descriptor = Read("level.cform", Directory / "level.cform");
		}
		return Descriptor;
	}

	xr_span<const CollisionReader::Triangle> Triangles()
	{
		if (!StaticTriangles)
		{
			StaticTriangles = ReadCollision(Directory, Collision(), &Digests);
		}
		return *StaticTriangles;
	}

	xr_span<const LadderBake::Ladder> Ladders()
	{
		if (Spawn.empty())
		{
			Spawn = Read("level.spawn", Directory / "level.spawn");
			SpawnLadders = ReadLadders(Spawn);
		}
		return SpawnLadders;
	}

	GridAsset BindGrid(Bytes Data)
	{
		const auto Grid = ReadGridIdentity(Data);
		if (!Grid)
		{
			throw std::runtime_error("invalid native level.ai header or node count");
		}
		const auto Hash = Sha256(Data);
		Digests.emplace("level.ai", AssetDigest{AssetState::Present, Hash});
		return {*Grid, Hash};
	}

	AssetDigest GetDigest(xr_string_view Name, const fs::path& Materials)
	{
		const auto Match = Digests.find(Name);
		if (Match != Digests.end())
		{
			return Match->second;
		}
		const auto Path = Name == "gamemtl.xr" ? Materials : Directory / Name;
		if (Name == "level.spawn" && !fs::exists(Path))
		{
			Digests.emplace(Name, AssetDigest{});
		}
		else
		{
			Read(Name, Path);
		}
		return Digests.find(Name)->second;
	}

private:
	fs::path Directory;
	AssetMap Digests;
	std::vector<u8> Descriptor;
	std::optional<std::vector<CollisionReader::Triangle>> StaticTriangles;
	std::vector<u8> Spawn;
	std::vector<LadderBake::Ladder> SpawnLadders;
};

void RequireNewOutput(const fs::path& Path)
{
	if (fs::exists(Path))
	{
		throw std::runtime_error("output already exists: " + Path.string());
	}
}

void WriteNewFile(const fs::path& Path, Bytes Data)
{
	std::ofstream Output(Path, std::ios::binary | std::ios::noreplace);
	if (!Output)
	{
		throw std::runtime_error("could not create output: " + Path.string());
	}
	Output.write(reinterpret_cast<const char*>(Data.data()), std::streamsize(Data.size()));
	Output.close();
	if (!Output)
	{
		std::error_code CleanupIssue;
		fs::remove(Path, CleanupIssue);
		throw std::runtime_error("could not write output: " + Path.string());
	}
}

void ValidateMapName(xr_string_view Map, xr_string_view Version)
{
	if (!IsIdentifier(Map, 63) || !IsIdentifier(Version, 31, true))
	{
		throw std::runtime_error("invalid map name or version");
	}
}

void WriteLadderHeader(std::ostream& Output, const xr_array<u64, 2>& Guid)
{
	Output << "arena_ladders 1 " << std::hex << Guid[0] << ' ' << Guid[1] << std::dec << '\n';
}

void ExtractLadders(std::ostream& Output, MapAssets& Assets, Bytes GridBytes)
{
	const auto Ladders = Assets.Ladders();
	const auto Grid = ReadWalkGrid(GridBytes);
	const auto Triangles = Assets.Triangles();
	const auto Candidates = LadderBake::FindCandidates(Ladders, Grid.GetNodes(), Triangles);
	u32 Links = 0;
	for (std::size_t Index = 0; Index < Candidates.size(); ++Index)
	{
		const auto& Candidate = Candidates[Index];
		const auto& Ladder = Ladders[Index];
		std::cerr << (Ladder.Name.empty() ? "(invalid name)" : Ladder.Name) << ": " << LadderBake::Describe(Candidate.Status);
		if (!Ladder.Material.empty() && std::all_of(Ladder.Material.begin(), Ladder.Material.end(),
			[](char Ch) { return Ch >= 32 && Ch <= 126; }))
		{
			std::cerr << " material=" << Ladder.Material;
		}
		if (Ladder.Shape)
		{
			const auto Lower = Ladder.Shape->Lower();
			const auto Upper = Ladder.Shape->Upper();
			std::cerr << " bottom=(" << Lower.X << ',' << Lower.Y << ',' << Lower.Z <<
				") top=(" << Upper.X << ',' << Upper.Y << ',' << Upper.Z << ')';
		}
		if (Candidate.Status == LadderBake::CandidateStatus::Ready)
		{
			std::cerr << " nodes=" << Candidate.Lower << ',' << Candidate.Upper;
			Links += 2;
			if (Links > Multiplayer::ArenaLadders::MaxLinks)
			{
				std::cerr << '\n';
				throw std::runtime_error("level.spawn: automatic ladder links exceed the package limit");
			}
			Output << Ladder.Name << " up " << Candidate.Lower << ' ' << Candidate.Upper << ' ' << Candidate.Cost << '\n';
			Output << Ladder.Name << " down " << Candidate.Upper << ' ' << Candidate.Lower << ' ' << Candidate.Cost << '\n';
		}
		std::cerr << '\n';
	}
	std::cerr << "ladder candidates=" << Candidates.size() << " directed links=" << Links << '\n';
}

std::string BuildPackage(MapAssets& Assets, const fs::path& Materials, xr_string_view Map, xr_string_view Version, const GridIdentity& Grid, xr_string_view Payload, Bytes Stances = {})
{
	const auto Parts = ReadCollisionParts(Assets.Collision());
	if (!Parts)
	{
		throw std::runtime_error("invalid level.cform collision part count or descriptor");
	}
	std::ostringstream Package;
	Package.imbue(std::locale::classic());
	Package << SchemaTag << ' ' << (Stances.empty() ? SchemaVersion : StanceSchemaVersion) << '\n';
	Package << "map " << Map << ' ' << Version << ' ' << AgentProfile << '\n';
	Package << "parts " << *Parts << '\n';
	ForEachAsset(*Parts, [&](xr_string_view Name)
				 {
		const auto Asset = Assets.GetDigest(Name, Materials);
		Package << Name << ' ';
		if (Asset.State == AssetState::Missing)
		{
			Package << '-';
		}
		else
		{
			Package.write(Asset.Hash.data(), Asset.Hash.size());
		}
		Package << '\n';
		return true; });
	if (!Stances.empty())
	{
		const auto Hash = Sha256(Stances);
		Package << StanceName << ' ';
		Package.write(Hash.data(), Hash.size());
		Package << '\n';
	}
	const auto Hash = Sha256(AsBytes(Payload));
	Package << "links " << Payload.size() << ' ';
	Package.write(Hash.data(), Hash.size());
	Package << '\n'
			<< Payload;
	auto Text = std::move(Package).str();
	std::vector<Record> Records;
	const auto Checked = Validate(Text, {Map, Version, AgentProfile, Grid, *Parts}, Records, [&](xr_string_view Name)
								  { return Assets.GetDigest(Name, Materials); },
		Stances.empty() ? std::nullopt : std::optional{Stances});
	if (Checked.Code != Status::Ready)
	{
		throw std::runtime_error(std::string(Checked.File.data()) + ": " + Describe(Checked.Code));
	}
	return Text;
}

void ReportMaterialHash(MapAssets& Assets, const fs::path& Materials)
{
	const auto Hash = Assets.GetDigest("gamemtl.xr", Materials).Hash;
	std::cout.write(Hash.data(), Hash.size());
	std::cout << '\n';
}

void WritePackage(const fs::path& Directory, const fs::path& Materials, xr_string_view Map, xr_string_view Version, const fs::path* LadderSource, bool AutoLadders)
{
	ValidateMapName(Map, Version);
	const auto Destination = Directory / PackageName;
	RequireNewOutput(Destination);
	RequireNewOutput(Directory / StanceName);

	MapAssets Assets(Directory);
	const auto GridBytes = ReadFile(Directory / "level.ai");
	const auto Grid = Assets.BindGrid(GridBytes).Identity;

	std::string Payload;
	if (LadderSource)
	{
		const auto Data = ReadFile(*LadderSource, Multiplayer::ArenaLadders::MaxAttachmentBytes);
		Payload.assign(reinterpret_cast<const char*>(Data.data()), Data.size());
	}
	else
	{
		std::ostringstream DefaultLinks;
		DefaultLinks.imbue(std::locale::classic());
		WriteLadderHeader(DefaultLinks, Grid.Guid);
		if (AutoLadders)
		{
			ExtractLadders(DefaultLinks, Assets, GridBytes);
		}
		Payload = std::move(DefaultLinks).str();
	}
	const auto Package = BuildPackage(Assets, Materials, Map, Version, Grid, Payload);
	WriteNewFile(Destination, AsBytes(Package));
	ReportMaterialHash(Assets, Materials);
}

template <class Value, class... Format>
Value ReadNumber(xr_string_view Text, Format... Options)
{
	Value Result{};
	if (!Number(Text, Result, Options...))
	{
		throw std::runtime_error("invalid walk-grid number: " + std::string(Text));
	}
	return Result;
}

bool ReadNodeLinks(xr_string_view& Row, xr_array<u32, 4>& Links)
{
	for (u32& Link : Links)
	{
		const auto Field = Token(Row);
		if (Field != "-" && (!Number(Field, Link) || Link == WalkGrid::NoNode))
		{
			return false;
		}
	}
	return true;
}

bool ParseBakedNode(xr_string_view X, xr_string_view Row, bool HasStances, WalkGrid::BakedNode& Node)
{
	if (!Number(X, Node.Position.X) || !Number(Token(Row), Node.Position.Y) || !Number(Token(Row), Node.Position.Z) ||
		!Number(Token(Row), Node.Plane) || !Number(Token(Row), Node.HighCover) || !Number(Token(Row), Node.LowCover) ||
		!ReadNodeLinks(Row, Node.Links))
	{
		return false;
	}
	if (HasStances)
	{
		const auto Pose = Token(Row);
		if (Pose != "standing" && Pose != "crouching" && Pose != "both")
		{
			return false;
		}
		WalkGrid::CrouchTraversal Stance{Pose == "crouching"};
		if (!ReadNodeLinks(Row, Stance.Links))
		{
			return false;
		}
		if (Pose != "standing")
		{
			Node.Crouch = Stance;
		}
		else if (Stance.Links != WalkGrid::CrouchTraversal{}.Links)
		{
			return false;
		}
	}
	return Token(Row).empty();
}

struct CoverInputs
{
	fs::path Directory;
	fs::path Materials;
};

WalkGrid::CoverSampler ReadCoverSampler(MapAssets& Assets, const CoverInputs& Inputs)
{
	const auto Materials = CollisionReader::ReadGameMaterials(Assets.Read("gamemtl.xr", Inputs.Materials));
	if (!Materials)
	{
		throw std::runtime_error(Inputs.Materials.string() + ": " + CollisionReader::Describe(Materials.error()));
	}
	const auto Triangles = Assets.Triangles();
	auto Sampler = CoverBake::Build(Triangles, *Materials);
	if (!Sampler)
	{
		const auto& Issue = Sampler.error();
		std::string Message = (Inputs.Directory / "level.cform").string() + ": " + CoverBake::Describe(Issue.Code) +
							  " at triangle " + std::to_string(Issue.Index);
		if (Issue.Code == CoverBake::Error::InvalidMaterial)
		{
			Message += " (ID " + std::to_string(Issue.MaterialId) + " in " + Inputs.Materials.string() + ')';
		}
		throw std::runtime_error(Message);
	}
	return std::move(*Sampler);
}

enum class BakeDestination { NativeGrid, NavigationPackage };

struct BakedRecipe
{
	std::vector<WalkGrid::BakedNode> Nodes;
	bool HasStances;
	std::optional<StanceProfile> Profile;
};

BakedRecipe ReadBakedNodes(const fs::path& Source, WalkGrid::WriteOptions& Options, BakeDestination Destination)
{
	const u32 Capacity = WalkGrid::MaxWritableNodes(Options.Version);
	if (!Capacity)
	{
		throw std::runtime_error(WalkGrid::Describe(WalkGrid::WriteError::UnsupportedVersion));
	}
	std::ifstream Input(Source);
	std::string Line;
	if (!std::getline(Input, Line))
	{
		throw std::runtime_error("missing or empty baked nodes: " + Source.string());
	}
	xr_string_view Header = Line;
	const auto Format = Token(Header);
	const auto Version = Token(Header);
	const bool HasProfile = Version == "3";
	const bool HasStances = HasProfile || Version == "2";
	if (Format == "arena_baked_nodes" && HasStances && Destination == BakeDestination::NativeGrid)
	{
		throw std::runtime_error(Source.string() + ":1: " + WalkGrid::Describe(WalkGrid::WriteError::UnsupportedStance));
	}
	if (Format != "arena_baked_nodes" || (!HasStances && Version != "1") ||
		!Number(Token(Header), Options.SourceGuid[0], 16) || !Number(Token(Header), Options.SourceGuid[1], 16))
	{
		throw std::runtime_error(Source.string() + ":1: invalid baked node header");
	}
	const auto Hash = Token(Header);
	if ((!HasProfile && !Token(Header).empty()) || (Hash != "-" && !IsDigest(Hash)))
	{
		throw std::runtime_error(Source.string() + ":1: invalid baked node source hash");
	}
	if (Hash != "-")
	{
		std::ranges::copy(Hash, Options.SourceHash.begin());
	}
	std::optional<StanceProfile> Profile;
	if (HasProfile)
	{
		StanceProfile Extents{};
		if (Token(Header) != "profile" ||
			!Number(Token(Header), Extents.Standing.HalfWidth) || !Number(Token(Header), Extents.Standing.Height) ||
			!Number(Token(Header), Extents.Crouching.HalfWidth) || !Number(Token(Header), Extents.Crouching.Height) ||
			!Token(Header).empty() || !ValidStanceProfile(Extents))
		{
			throw std::runtime_error(Source.string() + ":1: invalid baked stance profile");
		}
		Profile = Extents;
	}
	std::vector<WalkGrid::BakedNode> Nodes;
	std::size_t LineNumber = 1;
	while (std::getline(Input, Line))
	{
		++LineNumber;
		xr_string_view Row = Line;
		const auto X = Token(Row);
		if (X.empty())
		{
			continue;
		}
		if (Nodes.size() == Capacity)
		{
			throw std::runtime_error(WalkGrid::Describe(WalkGrid::WriteError::InvalidNodeCount));
		}
		WalkGrid::BakedNode Node{};
		if (!ParseBakedNode(X, Row, HasStances, Node))
		{
			throw std::runtime_error(Source.string() + ':' + std::to_string(LineNumber) + ": invalid baked node");
		}
		Nodes.push_back(Node);
	}
	if (!Input.eof() || Input.bad())
	{
		throw std::runtime_error("could not read baked nodes: " + Source.string());
	}

	return {std::move(Nodes), HasStances, Profile};
}

std::vector<StanceNode> TakeStances(const fs::path& Source, xr_span<WalkGrid::BakedNode> Nodes)
{
	static_assert(NoCrouchLink == WalkGrid::NoNode);
	std::vector<StanceNode> Stances(Nodes.size());
	for (u32 Index = 0; Index < Nodes.size(); ++Index)
	{
		const auto& Node = Nodes[Index];
		const bool RequiresCrouch = Node.Crouch && Node.Crouch->Required;
		const auto Fail = [&](const char* Issue)
		{
			throw std::runtime_error(Source.string() + ": " + Issue + " at source node " + std::to_string(Index));
		};
		for (u32 Target : Node.Links)
		{
			if (Target != WalkGrid::NoNode && (RequiresCrouch ||
				(Target < Nodes.size() && Nodes[Target].Crouch && Nodes[Target].Crouch->Required)))
			{
				Fail("standing link connects a crouch-only node");
			}
		}
		if (Node.Crouch)
		{
			for (u32 Target : Node.Crouch->Links)
			{
				if (Target != NoCrouchLink && (Target >= Nodes.size() || Target == Index || !Nodes[Target].Crouch))
				{
					Fail("invalid crouch link");
				}
			}
			Stances[Index] = {RequiresCrouch ? Stance::Crouching : Stance::Both, Node.Crouch->Links};
		}
	}
	// The native writer receives only the standing projection of the validated recipe.
	for (auto& Node : Nodes)
	{
		Node.Crouch.reset();
	}
	return Stances;
}

std::vector<u8> RemapStances(xr_span<const StanceNode> Stances, const WalkGrid::SerializedGrid& Grid, std::optional<StanceProfile> Profile)
{
	if (Stances.empty())
	{
		return {};
	}
	const auto OldToNew = Grid.GetOldToNew();
	std::vector<StanceNode> Remapped(Stances.size());
	for (u32 Index = 0; Index < Stances.size(); ++Index)
	{
		auto& Node = Remapped[OldToNew[Index]];
		Node = Stances[Index];
		for (u32& Link : Node.Links)
		{
			if (Link != NoCrouchLink)
			{
				Link = OldToNew[Link];
			}
		}
	}
	return SerializeStances(Grid.GetGuid(), Remapped, Profile);
}

WalkGrid::SerializedGrid BakeGrid(const fs::path& Source, xr_span<const WalkGrid::BakedNode> Nodes, const WalkGrid::WriteOptions& Options, const WalkGrid::CoverSampler& SampleCover)
{
	auto Candidate = WalkGrid::SerializedGrid::Write(Nodes, Options, SampleCover);
	if (!Candidate)
	{
		const auto& Issue = Candidate.error();
		std::string Message = Source.string() + ": " + WalkGrid::Describe(Issue.Code);
		if (Issue.Node != WalkGrid::NoNode)
		{
			Message += " at source node " + std::to_string(Issue.Node);
		}
		throw std::runtime_error(Message);
	}
	return std::move(*Candidate);
}

WalkGrid::WriteOptions GridWriteOptions(const char* Version, const char* CellSize, const char* GuidLow, const char* GuidHigh)
{
	return {ReadNumber<u32>(Version), ReadNumber<f32>(CellSize), {}, {ReadNumber<u64>(GuidLow, 16), ReadNumber<u64>(GuidHigh, 16)}};
}

void WriteWalkGrid(const fs::path& Source, const fs::path& Destination, WalkGrid::WriteOptions Options, const std::optional<CoverInputs>& Cover)
{
	const auto Recipe = ReadBakedNodes(Source, Options, BakeDestination::NativeGrid);
	WalkGrid::CoverSampler SampleCover;
	if (Cover)
	{
		MapAssets Assets(Cover->Directory);
		SampleCover = ReadCoverSampler(Assets, *Cover);
	}
	const auto Candidate = BakeGrid(Source, Recipe.Nodes, Options, SampleCover);
	const auto Data = Candidate.GetBytes();
	WriteNewFile(Destination, Data);

	const auto Digest = Sha256(Data);
	std::cout << "grid " << std::hex << Candidate.GetGuid()[0] << ' ' << Candidate.GetGuid()[1] << std::dec << ' ';
	std::cout.write(Digest.data(), Digest.size());
	std::cout << '\n';
	const auto OldToNew = Candidate.GetOldToNew();
	for (u32 SourceNode = 0; SourceNode < OldToNew.size(); ++SourceNode)
	{
		std::cout << SourceNode << ' ' << OldToNew[SourceNode] << '\n';
	}
}

WalkGrid::Point ReadPoint(xr_span<char* const> Fields)
{
	return {ReadNumber<f32>(Fields[0]), ReadNumber<f32>(Fields[1]), ReadNumber<f32>(Fields[2])};
}

void GenerateWalkGrid(const fs::path& Directory, const fs::path& MaterialsPath, const fs::path& Destination, f32 CellSize, f32 HeightTolerance, xr_span<char* const> Options)
{
	RequireNewOutput(Destination);
	std::optional<WalkGrid::WorldBox> Bounds;
	std::optional<WalkGrid::StandingProfile> Standing;
	std::optional<WalkGrid::BodyDimensions> Crouch;
	std::optional<WalkGrid::StepLimits> Steps;
	std::optional<f32> Roughness;
	std::vector<WalkGrid::Point> Seeds, Required;
	std::vector<WalkGrid::WorldBox> Excluded;
	while (!Options.empty())
	{
		const xr_string_view Flag = Options.front();
		Options = Options.subspan(1);
		if ((Flag == "--bounds" || Flag == "--exclude-box") && Options.size() >= 6)
		{
			const WalkGrid::WorldBox Box{ReadPoint(Options), ReadPoint(Options.subspan(3))};
			Options = Options.subspan(6);
			if (Flag == "--exclude-box")
			{
				Excluded.push_back(Box);
			}
			else
			{
				if (Bounds)
				{
					throw std::runtime_error("--bounds may only be specified once");
				}
				Bounds = Box;
			}
			continue;
		}
		if (Flag == "--standing" && !Standing && Options.size() >= 3)
		{
			Standing = {ReadNumber<f32>(Options[0]), ReadNumber<f32>(Options[1]), ReadNumber<f32>(Options[2])};
			Options = Options.subspan(3);
			continue;
		}
		if (Flag == "--crouch" && !Crouch && Options.size() >= 2)
		{
			Crouch = {ReadNumber<f32>(Options[0]), ReadNumber<f32>(Options[1])};
			Options = Options.subspan(2);
			continue;
		}
		if (Flag == "--steps" && !Steps && Options.size() >= 2)
		{
			Steps = {ReadNumber<f32>(Options[0]), ReadNumber<f32>(Options[1])};
			Options = Options.subspan(2);
			continue;
		}
		if (Flag == "--roughness" && !Roughness && !Options.empty())
		{
			Roughness = ReadNumber<f32>(Options[0]);
			Options = Options.subspan(1);
			continue;
		}
		if ((Flag == "--seed" || Flag == "--require") && Options.size() >= 3)
		{
			(Flag == "--seed" ? Seeds : Required).push_back(ReadPoint(Options));
			Options = Options.subspan(3);
			continue;
		}
		throw std::runtime_error("invalid walk-grid generation option: " + std::string(Flag));
	}
	if (!Bounds || !Standing)
	{
		throw std::runtime_error("walk-grid generation requires --bounds and --standing");
	}
	const auto Materials = CollisionReader::ReadGameMaterials(ReadFile(MaterialsPath));
	if (!Materials)
	{
		throw std::runtime_error(MaterialsPath.string() + ": " + CollisionReader::Describe(Materials.error()));
	}
	const auto CollisionPath = Directory / "level.cform";
	const auto Triangles = ReadCollision(Directory, ReadFile(CollisionPath));
	const auto Nodes = WalkGrid::Generate(Triangles, *Materials, {*Bounds, *Standing, CellSize, HeightTolerance, Steps.value_or(WalkGrid::StepLimits{}), Crouch, Roughness.value_or(0.f)}, Seeds, Required, Excluded);
	if (!Nodes)
	{
		const auto& Issue = Nodes.error();
		std::string Label;
		using enum WalkGrid::GenerateError;
		switch (Issue.Code)
		{
			case InvalidSeed:
			case AmbiguousSeed:
				Label = "seed " + std::to_string(Issue.Index) + ": ";
				break;
			case UnreachableRequired:
				Label = "required point " + std::to_string(Issue.Index) + ": ";
				break;
			case InvalidExclusion:
				Label = "excluded box " + std::to_string(Issue.Index) + ": ";
				break;
			case InvalidTriangle:
			case InvalidMaterial:
				Label = CollisionPath.string() + " triangle " + std::to_string(Issue.Index) + ": ";
				break;
			default:
				break;
		}
		std::string Message = Label + WalkGrid::Describe(Issue.Code);
		if (Issue.Code == InvalidMaterial)
		{
			Message += " ID " + std::to_string(Issue.MaterialId);
		}
		throw std::runtime_error(Message);
	}
	const auto Profile = Crouch ? std::optional{StanceProfile{{Standing->HalfWidth, Standing->Height}, *Crouch}} : std::nullopt;
	const auto Recipe = WalkGrid::SerializeGeneratedNodes(*Nodes, Profile);
	WriteNewFile(Destination, AsBytes(Recipe));
	std::cout << "generated nodes=" << Nodes->size() << '\n';
}

std::string DescribeWalkIssue(WalkGrid::ReachabilityIssue Problem)
{
	using enum WalkGrid::ReachabilityError;
	switch (Problem.Code)
	{
	case MissingSeeds: return "at least one --seed is required";
	case InvalidSeed: return "seed node out of range: " + std::to_string(Problem.Node);
	case InvalidExclusion: return "excluded node out of range: " + std::to_string(Problem.Node);
	case ExcludedSeed: return "seed projects to excluded node " + std::to_string(Problem.Node);
	}
	return "invalid walk-grid query";
}

bool CheckWalkGrid(const fs::path& Path, f32 HeightTolerance, xr_span<char* const> Options)
{
	if (!std::isfinite(HeightTolerance) || HeightTolerance < 0.f)
	{
		throw std::runtime_error("walk-grid height tolerance must be finite and nonnegative");
	}
	const auto Grid = ReadWalkGrid(ReadFile(Path));
	std::vector<u32> Seeds;
	std::vector<u32> Excluded;
	std::vector<std::optional<u32>> Required;
	while (!Options.empty())
	{
		const xr_string_view Flag = Options.front();
		Options = Options.subspan(1);
		if (Flag == "--exclude" && !Options.empty())
		{
			Excluded.push_back(ReadNumber<u32>(Options.front()));
			Options = Options.subspan(1);
			continue;
		}
		if ((Flag != "--seed" && Flag != "--require") || Options.size() < 3)
		{
			throw std::runtime_error("expected --seed x y z, --require x y z, or --exclude node");
		}
		const auto Position = ReadPoint(Options);
		Options = Options.subspan(3);
		const auto Node = Grid.Project(Position, HeightTolerance);
		if (Flag == "--require")
		{
			Required.push_back(Node);
			continue;
		}
		if (!Node)
		{
			throw std::runtime_error("seed[" + std::to_string(Seeds.size()) + "] has no unique layer within tolerance");
		}
		Seeds.push_back(*Node);
	}
	if (Required.empty())
	{
		throw std::runtime_error("at least one --require is required");
	}
	const auto Visits = Grid.FindReachable(Seeds, Excluded);
	if (!Visits)
	{
		throw std::runtime_error(DescribeWalkIssue(Visits.error()));
	}
	bool Passed = true;
	for (std::size_t Index = 0; Index < Required.size(); ++Index)
	{
		std::cout << "required[" << Index << "] ";
		if (const auto Node = Required[Index])
		{
			const auto State = (*Visits)[*Node];
			const bool IsReached = State == WalkGrid::Visit::Reached;
			std::cout << "node=" << *Node << ' ' << (IsReached ? "reachable" : State == WalkGrid::Visit::Excluded ? "excluded" : "unreachable") << '\n';
			Passed = Passed && IsReached;
		}
		else
		{
			std::cout << "no unique layer within tolerance\n";
			Passed = false;
		}
	}
	return Passed;
}

Annotations::Source ValidateAnnotations(xr_string_view Text, const Annotations::Identity& Identity, const WalkGrid::Grid& Grid, MapAssets& Assets, xr_string_view Label)
{
	const auto VerifyLadder = [&](xr_string_view Name, const WalkGrid::WalkNode& Lower, const WalkGrid::WalkNode& Upper)
	{
		const auto Ladders = Assets.Ladders();
		return LadderBake::CheckAuthoredLadder(Name, Lower, Upper, Ladders, Assets.Triangles());
	};
	auto Checked = Annotations::Validate(Text, Identity, Grid.GetNodes(), VerifyLadder);
	if (!Checked)
	{
		const auto& Issue = Checked.error();
		auto Message = std::string(Label) + ':' + std::to_string(Issue.Line) + ": " + Annotations::Describe(Issue.Code);
		if (Issue.Code == Annotations::Error::InvalidLanding)
		{
			Message += ": ";
			Message += LadderBake::Describe(Issue.Landing);
		}
		throw std::runtime_error(Message);
	}
	return std::move(*Checked);
}

void CheckAnnotations(const fs::path& Directory, xr_string_view Map, xr_string_view Version, const fs::path& SourcePath)
{
	ValidateMapName(Map, Version);
	const auto Source = ReadFile(SourcePath, Annotations::MaxSourceBytes);
	const xr_string_view Text(reinterpret_cast<const char*>(Source.data()), Source.size());
	const auto GridBytes = ReadFile(Directory / "level.ai");
	const auto Grid = ReadWalkGrid(GridBytes);
	MapAssets Assets(Directory);
	const auto Checked = ValidateAnnotations(Text, {Map, Version, Grid.GetGuid(), Sha256(GridBytes)}, Grid, Assets, SourcePath.string());
	std::cout << "annotations valid: links=" << Checked.Links.size() << " areas=" << Checked.Areas.size() << '\n';
}

struct AnnotationInputs
{
	fs::path OriginalGrid;
	fs::path Source;
};

std::string RemapAnnotations(const WalkGrid::SerializedGrid& Candidate, const AnnotationInputs& Inputs, MapAssets& Assets, xr_string_view Map, xr_string_view Version)
{
	const auto GridBytes = ReadFile(Inputs.OriginalGrid);
	const auto Grid = ReadWalkGrid(GridBytes);
	const auto GridHash = Sha256(GridBytes);
	if (Grid.GetGuid() != Candidate.GetSourceGuid() || GridHash != Candidate.GetSourceHash())
	{
		throw std::runtime_error(Inputs.OriginalGrid.string() + ": baked source grid GUID or SHA-256 does not match level.ai");
	}
	if (Grid.GetNodes().size() != Candidate.GetOldToNew().size())
	{
		throw std::runtime_error(Inputs.OriginalGrid.string() + ": baked source node count must match the original grid");
	}
	const auto SourceBytes = ReadFile(Inputs.Source, Annotations::MaxSourceBytes);
	const xr_string_view Text(reinterpret_cast<const char*>(SourceBytes.data()), SourceBytes.size());
	auto Authored = ValidateAnnotations(Text, {Map, Version, Grid.GetGuid(), GridHash}, Grid, Assets, Inputs.Source.string());
	const auto Remapped = Annotations::RemapNodes(std::move(Authored), Candidate);
	if (!Remapped)
	{
		throw std::runtime_error(Inputs.Source.string() + ": " + Annotations::Describe(Remapped.error().Code));
	}
	return Annotations::Serialize(*Remapped, Map, Version);
}

struct OutputFile
{
	fs::path Path;
	Bytes Data;
};

void WritePackageFiles(xr_span<const OutputFile> Outputs)
{
	// Keep the staging directory reusable after an I/O failure.
	std::size_t Index = 0;
	try
	{
		for (; Index < Outputs.size(); ++Index)
		{
			const auto& [Path, Data] = Outputs[Index];
			if (!Data.empty())
			{
				WriteNewFile(Path, Data);
			}
		}
	}
	catch (...)
	{
		while (Index > 0)
		{
			const auto& [Path, Data] = Outputs[--Index];
			if (!Data.empty())
			{
				std::error_code CleanupIssue;
				fs::remove(Path, CleanupIssue);
			}
		}
		throw;
	}
}

void BakePackage(const CoverInputs& Cover, xr_string_view Map, xr_string_view Version, const fs::path& BakedSource, WalkGrid::WriteOptions Options, const std::optional<AnnotationInputs>& AnnotationSource)
{
	ValidateMapName(Map, Version);
	const auto GridPath = Cover.Directory / "level.ai";
	const auto PackagePath = Cover.Directory / PackageName;
	const auto StancePath = Cover.Directory / StanceName;
	const auto SidecarPath = Cover.Directory / "w1-annotations.txt";
	RequireNewOutput(PackagePath);
	RequireNewOutput(GridPath);
	RequireNewOutput(StancePath);
	if (AnnotationSource)
	{
		RequireNewOutput(SidecarPath);
	}

	auto Recipe = ReadBakedNodes(BakedSource, Options, BakeDestination::NavigationPackage);
	const auto Stances = Recipe.HasStances ? TakeStances(BakedSource, Recipe.Nodes) : std::vector<StanceNode>{};
	MapAssets Assets(Cover.Directory);
	const auto Candidate = BakeGrid(BakedSource, Recipe.Nodes, Options, ReadCoverSampler(Assets, Cover));
	const auto StanceData = RemapStances(Stances, Candidate, Recipe.Profile);
	const auto [Grid, GridHash] = Assets.BindGrid(Candidate.GetBytes());
	std::ostringstream Payload;
	Payload.imbue(std::locale::classic());
	Payload << std::setprecision(std::numeric_limits<f32>::max_digits10);
	WriteLadderHeader(Payload, Grid.Guid);
	std::string Remapped;
	if (AnnotationSource)
	{
		Remapped = RemapAnnotations(Candidate, *AnnotationSource, Assets, Map, Version);
		const auto Native = ReadWalkGrid(Candidate.GetBytes());
		const auto Checked = ValidateAnnotations(Remapped, {Map, Version, Grid.Guid, GridHash}, Native, Assets, "rebaked annotations");
		for (const auto& Link : Checked.Links)
		{
			Payload << Link.Name << (Link.Travel == Annotations::Direction::Up ? " up " : " down ")
					<< Link.Entry << ' ' << Link.Exit << ' ' << Link.Cost << '\n';
		}
	}
	const auto Package = BuildPackage(Assets, Cover.Materials, Map, Version, Grid, Payload.view(), StanceData);
	// Publish the manifest after the files it binds.
	const OutputFile Outputs[]{{GridPath, Candidate.GetBytes()}, {SidecarPath, AsBytes(Remapped)}, {StancePath, StanceData}, {PackagePath, AsBytes(Package)}};
	WritePackageFiles(Outputs);
	ReportMaterialHash(Assets, Cover.Materials);
}
} // namespace

int main(int ArgumentCount, char** Arguments)
{
	const xr_string_view Command = ArgumentCount >= 2 ? Arguments[1] : "";
	const bool Audit = Command == "--check-walk-grid";
	const bool Generate = Command == "--generate-walk-grid";
	const bool ValidateAnnotations = Command == "--check-annotations";
	const bool BuildNavigation = Command == "--bake-package";
	const bool WriteNative = Command == "--write-walk-grid";
	const bool BakeCover = WriteNative && ArgumentCount == 11 && xr_string_view(Arguments[8]) == "--bake-cover";
	if ((Audit && ArgumentCount < 4) || (ValidateAnnotations && ArgumentCount != 6) ||
		(WriteNative && ArgumentCount != 8 && !BakeCover) ||
		(BuildNavigation && ArgumentCount != 11 && ArgumentCount != 13) || (Generate && ArgumentCount < 7) ||
		(!Audit && !WriteNative && !BuildNavigation && !Generate && ArgumentCount != 5 && ArgumentCount != 6))
	{
		std::cerr << "Usage: ArenaNavPack <staged-map-directory> <gamemtl.xr> <map> <version> [ladder-source | --extract-ladders]\n"
					 "       ArenaNavPack --check-walk-grid <level.ai> <height-tolerance> --seed x y z --require x y z [--exclude node]\n"
					 "       ArenaNavPack --generate-walk-grid <map-directory> <gamemtl.xr> <baked-nodes> <cell-size> <height-tolerance> --bounds minX minY minZ maxX maxY maxZ --standing half-width height max-slope-degrees [--steps max-up max-down] [--crouch half-width height] [--roughness height] --seed x y z [--require x y z] [--exclude-box minX minY minZ maxX maxY maxZ]\n"
					 "       ArenaNavPack --check-annotations <staged-map-directory> <map> <version> <annotation-file>\n"
					 "       ArenaNavPack --write-walk-grid <baked-nodes> <candidate-level.ai> <version> <cell-size> <guid-low-hex> <guid-high-hex> [--bake-cover <staged-map-directory> <gamemtl.xr>]\n"
					 "       ArenaNavPack --bake-package <staged-map-directory> <gamemtl.xr> <map> <version> <baked-nodes> <native-version> <cell-size> <guid-low-hex> <guid-high-hex> [<original-level.ai> <annotation-file>]\n";
		return 1;
	}
	try
	{
		if (Generate)
		{
			GenerateWalkGrid(Arguments[2], Arguments[3], Arguments[4], ReadNumber<f32>(Arguments[5]), ReadNumber<f32>(Arguments[6]), {Arguments + 7, std::size_t(ArgumentCount - 7)});
			return 0;
		}
		if (Audit)
		{
			return CheckWalkGrid(Arguments[2], ReadNumber<f32>(Arguments[3]), {Arguments + 4, std::size_t(ArgumentCount - 4)}) ? 0 : 1;
		}
		if (ValidateAnnotations)
		{
			CheckAnnotations(Arguments[2], Arguments[3], Arguments[4], Arguments[5]);
			return 0;
		}
		if (WriteNative)
		{
			const auto Cover = BakeCover ? std::optional(CoverInputs{Arguments[9], Arguments[10]}) : std::nullopt;
			WriteWalkGrid(Arguments[2], Arguments[3], GridWriteOptions(Arguments[4], Arguments[5], Arguments[6], Arguments[7]), Cover);
			return 0;
		}
		if (BuildNavigation)
		{
			const auto Annotations = ArgumentCount == 13 ? std::optional(AnnotationInputs{Arguments[11], Arguments[12]}) : std::nullopt;
			BakePackage({Arguments[2], Arguments[3]}, Arguments[4], Arguments[5], Arguments[6], GridWriteOptions(Arguments[7], Arguments[8], Arguments[9], Arguments[10]), Annotations);
			return 0;
		}
		const xr_string_view Option = ArgumentCount == 6 ? Arguments[5] : "";
		const bool AutoLadders = Option == "--extract-ladders";
		const fs::path Source = AutoLadders ? xr_string_view{} : Option;
		WritePackage(Arguments[1], Arguments[2], Arguments[3], Arguments[4], Source.empty() ? nullptr : &Source, AutoLadders);
		return 0;
	}
	catch (const std::exception& Error)
	{
		std::cerr << Error.what() << '\n';
		return 1;
	}
}
