#include "Annotations.h"
#include "LadderBake.h"
#include "CFormReader.h"
#include "WalkGrid.h"

#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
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
namespace LadderBake = Multiplayer::ArenaLadders::Bake;
namespace CollisionReader = Multiplayer::ArenaCollision;
namespace WalkGrid = Multiplayer::ArenaWalkGrid;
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

void ExtractLadders(std::ostream& Output, const fs::path& Directory, Bytes GridBytes, Bytes Collision, AssetMap& Assets)
{
	const auto Spawn = ReadFile(Directory / "level.spawn");
	Assets.emplace("level.spawn", AssetDigest{AssetState::Present, Sha256(Spawn)});
	const auto Ladders = ReadLadders(Spawn);
	const auto Grid = ReadWalkGrid(GridBytes);
	const auto Triangles = ReadCollision(Directory, Collision, &Assets);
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

void WritePackage(const fs::path& Directory, const fs::path& Materials, xr_string_view Map,
	xr_string_view Version, const fs::path* LadderSource, bool AutoLadders)
{
	if (!IsIdentifier(Map, 63) || !IsIdentifier(Version, 31, true))
	{
		throw std::runtime_error("invalid map name or version");
	}
	const auto Destination = Directory / PackageName;
	if (fs::exists(Destination))
	{
		throw std::runtime_error("navigation package already exists: " + Destination.string());
	}

	AssetMap Assets;
	const auto GridBytes = ReadFile(Directory / "level.ai");
	Assets.emplace("level.ai", AssetDigest{AssetState::Present, Sha256(GridBytes)});
	const auto Grid = ReadGridIdentity(GridBytes);
	if (!Grid)
	{
		throw std::runtime_error("invalid native level.ai header or node count");
	}
	const auto Collision = ReadFile(Directory / "level.cform");
	Assets.emplace("level.cform", AssetDigest{AssetState::Present, Sha256(Collision)});
	const auto Parts = ReadCollisionParts(Collision);
	if (!Parts)
	{
		throw std::runtime_error("invalid level.cform collision part count or descriptor");
	}

	std::string Payload;
	if (LadderSource)
	{
		const auto Data = ReadFile(*LadderSource, Multiplayer::ArenaLadders::MaxAttachmentBytes);
		Payload.assign(reinterpret_cast<const char*>(Data.data()), Data.size());
	}
	else
	{
		std::ostringstream DefaultLinks;
		DefaultLinks << "arena_ladders 1 " << std::hex << Grid->Guid[0] << ' ' << Grid->Guid[1] << '\n';
		DefaultLinks << std::dec;
		if (AutoLadders)
		{
			ExtractLadders(DefaultLinks, Directory, GridBytes, Collision, Assets);
		}
		Payload = DefaultLinks.str();
	}

	std::ostringstream Package;
	Package << SchemaTag << ' ' << SchemaVersion << '\n';
	Package << "map " << Map << ' ' << Version << ' ' << AgentProfile << '\n';
	Package << "parts " << *Parts << '\n';
	ForEachAsset(*Parts, [&](xr_string_view Name)
	{
		const auto Path = Name == "gamemtl.xr" ? Materials : Directory / Name;
		auto Match = Assets.find(Name);
		if (Match == Assets.end())
		{
			AssetDigest Asset;
			if (Name != "level.spawn" || fs::exists(Path))
			{
				Asset = {AssetState::Present, Sha256(ReadFile(Path))};
			}
			Match = Assets.emplace(Name, Asset).first;
		}
		Package << Name << ' ';
		if (Match->second.State == AssetState::Missing)
		{
			Package << '-';
		}
		else
		{
			const auto& Hash = Match->second.Hash;
			Package.write(Hash.data(), Hash.size());
		}
		Package << '\n';
		return true;
	});

	const auto Hash = Sha256(AsBytes(Payload));
	Package << "links " << Payload.size() << ' ';
	Package.write(Hash.data(), Hash.size());
	Package << '\n' << Payload;
	const auto Text = Package.str();
	std::vector<Record> Records;
	const auto Checked = Validate(Text, {Map, Version, AgentProfile, *Grid, *Parts}, Records,
		[&](xr_string_view Name) { return Assets.find(Name)->second; });
	if (Checked.Code != Status::Ready)
	{
		throw std::runtime_error(std::string(Checked.File.data()) + ": " + Describe(Checked.Code));
	}

	std::ofstream Output(Destination, std::ios::binary | std::ios::noreplace);
	Output.write(Text.data(), std::streamsize(Text.size()));
	Output.close();
	if (!Output)
	{
		throw std::runtime_error("could not write navigation package: " + Destination.string());
	}
	const auto& MaterialHash = Assets.at("gamemtl.xr").Hash;
	std::cout.write(MaterialHash.data(), MaterialHash.size());
	std::cout << '\n';
}

template <class Value>
Value ReadNumber(xr_string_view Text)
{
	Value Number{};
	const char* End = Text.data() + Text.size();
	const auto Parsed = std::from_chars(Text.data(), End, Number);
	if (Parsed.ec != std::errc{} || Parsed.ptr != End)
	{
		throw std::runtime_error("invalid walk-grid number: " + std::string(Text));
	}
	return Number;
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
		const WalkGrid::Point Position{ReadNumber<f32>(Options[0]), ReadNumber<f32>(Options[1]), ReadNumber<f32>(Options[2])};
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

void CheckAnnotations(const fs::path& Directory, xr_string_view Map, xr_string_view Version, const fs::path& SourcePath)
{
	if (!IsIdentifier(Map, 63) || !IsIdentifier(Version, 31, true))
	{
		throw std::runtime_error("invalid map name or version");
	}
	const auto Source = ReadFile(SourcePath, Annotations::MaxSourceBytes);
	const xr_string_view Text(reinterpret_cast<const char*>(Source.data()), Source.size());
	const auto GridBytes = ReadFile(Directory / "level.ai");
	const auto Grid = ReadWalkGrid(GridBytes);
	const Annotations::Identity Identity{Map, Version, Grid.GetGuid(), Sha256(GridBytes)};

	std::vector<u8> Spawn;
	std::vector<LadderBake::Ladder> Ladders;
	std::vector<CollisionReader::Triangle> Triangles;
	const auto VerifyLadderLambda = [&](xr_string_view Name, const WalkGrid::WalkNode& Lower, const WalkGrid::WalkNode& Upper)
	{
		if (Spawn.empty())
		{
			Spawn = ReadFile(Directory / "level.spawn");
			Ladders = ReadLadders(Spawn);
			Triangles = ReadCollision(Directory, ReadFile(Directory / "level.cform"));
		}
		return LadderBake::CheckAuthoredLadder(Name, Lower, Upper, Ladders, Triangles);
	};
	const auto Checked = Annotations::Validate(Text, Identity, Grid.GetNodes(), VerifyLadderLambda);
	if (!Checked)
	{
		const auto& Issue = Checked.error();
		auto Message = SourcePath.string() + ':' + std::to_string(Issue.Line) + ": " + Annotations::Describe(Issue.Code);
		if (Issue.Code == Annotations::Error::InvalidLanding)
		{
			Message += ": ";
			Message += LadderBake::Describe(Issue.Landing);
		}
		throw std::runtime_error(Message);
	}
	std::cout << "annotations valid: links=" << Checked->Links.size() << " areas=" << Checked->Areas.size() << '\n';
}
}

int main(int ArgumentCount, char** Arguments)
{
	const xr_string_view Command = ArgumentCount >= 2 ? Arguments[1] : "";
	const bool Audit = Command == "--check-walk-grid";
	const bool ValidateAnnotations = Command == "--check-annotations";
	if ((!Audit && ArgumentCount != 5 && ArgumentCount != 6) || (Audit && ArgumentCount < 4) ||
		(ValidateAnnotations && ArgumentCount != 6))
	{
		std::cerr << "Usage: ArenaNavPack <staged-map-directory> <gamemtl.xr> <map> <version> [ladder-source | --extract-ladders]\n"
			"       ArenaNavPack --check-walk-grid <level.ai> <height-tolerance> --seed x y z --require x y z [--exclude node]\n"
			"       ArenaNavPack --check-annotations <staged-map-directory> <map> <version> <annotation-file>\n";
		return 1;
	}
	try
	{
		if (Audit)
		{
			return CheckWalkGrid(Arguments[2], ReadNumber<f32>(Arguments[3]), {Arguments + 4, std::size_t(ArgumentCount - 4)}) ? 0 : 1;
		}
		if (ValidateAnnotations)
		{
			CheckAnnotations(Arguments[2], Arguments[3], Arguments[4], Arguments[5]);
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
