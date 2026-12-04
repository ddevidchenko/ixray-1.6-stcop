#include "../../../utils/ArenaNavPack/CoverBake.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <limits>

namespace ArenaCoverBakeTests
{
using namespace Multiplayer::ArenaCollision;
using Multiplayer::ArenaCover::Build;
using Multiplayer::ArenaWalkGrid::CoverWords;
using Multiplayer::ArenaWalkGrid::SerializedGrid;
using BakeError = Multiplayer::ArenaCover::Error;
using Multiplayer::ArenaWalkGrid::BakedNode;
using Multiplayer::ArenaWalkGrid::NoNode;
using Buffer = std::vector<u8>;

bool Expect(bool Passed, const char* Description)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Passed;
}

void Put(Buffer& Data, u32 Value, u32 Width = 4)
{
	for (u32 Byte = 0; Byte < Width; ++Byte)
	{
		Data.push_back(u8(Value >> (8 * Byte)));
	}
}

void Chunk(Buffer& Data, u32 Id, Bytes Payload)
{
	Put(Data, Id);
	Put(Data, u32(Payload.size()));
	Data.insert(Data.end(), Payload.begin(), Payload.end());
}

Buffer Record(u32 Id, u32 Flags, f32 Visibility)
{
	Buffer Main, FlagData, Factors, Result;
	Put(Main, Id);
	Main.insert(Main.end(), {'m', 0});
	Put(FlagData, Flags);
	for (f32 Factor : {1.f, 2.f, Visibility, 0.f})
	{
		Put(Factors, std::bit_cast<u32>(Factor));
	}
	Chunk(Result, 0x1000, Main);
	Chunk(Result, 0x1001, FlagData);
	Chunk(Result, 0x1003, Factors);
	return Result;
}

Buffer Library(Bytes Entries, u16 Version = 1)
{
	Buffer Data, VersionData;
	Put(VersionData, Version, 2);
	Chunk(Data, 0x1000, VersionData);
	Chunk(Data, 0x1002, Entries);
	return Data;
}

bool CheckMaterials()
{
	Buffer Entries;
	Chunk(Entries, 0, Record(205, 0x80, .5f));
	Chunk(Entries, 1, Record(15, 0x100, .75f));
	Chunk(Entries, 2, Record(9, 0x1000, 0.f));
	const auto Read = ReadGameMaterials(Library(Entries));
	bool Passed = Expect(Read && Read->size() == 3 && Read->contains(205) && Read->contains(15) && Read->contains(9) && Read->at(205).Visibility == .5f && !Read->at(205).Dynamic && Read->at(15).Dynamic && Read->at(9).Visibility == 0.f && Read->at(205).Passable && !Read->at(205).ActorObstacle && Read->at(9).ActorObstacle && !Read->at(9).Passable, "Visibility comes from the native factor field and uses persisted IDs, including passable static materials.");
	const auto WrongVersion = ReadGameMaterials(Library(Entries, 2));
	Passed &= Expect(!WrongVersion && WrongVersion.error() == MaterialError::UnsupportedVersion, "Unknown material formats fail.");
	auto Truncated = Library(Entries);
	Truncated.pop_back();
	const auto WrongSize = ReadGameMaterials(Truncated);
	Passed &= Expect(!WrongSize && WrongSize.error() == MaterialError::InvalidChunks, "Truncated chunk lengths fail.");
	auto Duplicated = Entries;
	Chunk(Duplicated, 3, Record(205, 0, 0.f));
	const auto Duplicate = ReadGameMaterials(Library(Duplicated));
	Passed &= Expect(!Duplicate && Duplicate.error() == MaterialError::DuplicateId, "Duplicate persisted IDs fail even when entry numbers are distinct.");
	for (const f32 Invalid : {-0.1f, 1.1f, std::numeric_limits<f32>::quiet_NaN()})
	{
		Buffer BadEntries;
		Chunk(BadEntries, 0, Record(11, 0, Invalid));
		const auto Bad = ReadGameMaterials(Library(BadEntries));
		Passed &= Expect(!Bad && Bad.error() == MaterialError::InvalidRecord, "Visibility outside [0,1] fails.");
	}
	Buffer Compressed;
	Chunk(Compressed, 0x80000000, Record(9, 0, 0.f));
	const auto Unsupported = ReadGameMaterials(Library(Compressed));
	Passed &= Expect(!Unsupported && Unsupported.error() == MaterialError::UnsupportedCompression, "A compressed material record fails explicitly.");
	return Passed;
}

void WallX(std::vector<Triangle>& Scene, f32 X, f32 Top, u16 MaterialId, bool Reverse = false)
{
	const Point A{X, 0, -40}, B{X, Top, -40}, C{X, Top, 40}, D{X, 0, 40};
	Scene.push_back({Reverse ? xr_array{C, B, A} : xr_array{A, B, C}, MaterialId});
	Scene.push_back({Reverse ? xr_array{D, C, A} : xr_array{A, C, D}, MaterialId});
}

u32 Exposure(u16 Word, u32 Direction)
{
	return (Word >> (Direction * 4)) & 15u;
}

const MaterialTable Materials{{9, {0, false}}, {15, {.75f, true}}, {205, {.5f, false}}, {999, {1, false}}};

bool CheckOpenAndWall()
{
	constexpr Point Lower{}, Upper{0, 3, 0};
	std::vector<Triangle> Scene{{{{{-40, 0, -40}, {0, 0, 40}, {40, 0, -40}}}, 9}};
	const auto Open = Build(Scene, Materials);
	bool Passed = Expect(Open && (*Open)(Lower).High == 0xffff && (*Open)(Lower).Low == 0xffff, "A floor in an open field gives fully exposed high and low bands.");
	WallX(Scene, 2, 1, 9);
	const auto Covered = Build(Scene, Materials);
	Passed &= Expect(Covered && (*Covered)(Lower).High == 0xffff && (*Covered)(Lower).Low == 0x808f, "An opaque waist-high wall blocks +X at 0.6 m, leaving standing exposure and the opposite direction open.");
	Passed &= Expect(Covered && (*Covered)(Upper).High == 0xffff && (*Covered)(Upper).Low == 0xffff, "A stacked node samples from its own Y level.");
	for (u32 Rotation = 0; Rotation < 4; ++Rotation)
	{
		std::vector<Triangle> Rotated;
		WallX(Rotated, 2, 2.f, 9, Rotation % 2 != 0);
		for (auto& Triangle : Rotated)
		{
			for (auto& Vertex : Triangle.Points)
			{
				for (u32 Turn = 0; Turn < Rotation; ++Turn)
				{
					Vertex = {-Vertex.Z, Vertex.Y, Vertex.X};
				}
			}
		}
		const u32 Facing = (2 + 4 - Rotation) % 4;
		const auto Sampler = Build(Rotated, Materials);
		const auto Words = Sampler ? (*Sampler)(Lower) : CoverWords{};
		Passed &= Expect(Sampler && Words.High == Words.Low && Exposure(Words.High, Facing) == 0 && Exposure(Words.High, (Facing + 2) % 4) == 15, "A tall two-sided wall maps to the native slot for each cardinal direction.");
	}
	return Passed;
}

bool CheckTransmissionAndRange()
{
	constexpr Point Origin{};
	std::vector<Triangle> Scene;
	WallX(Scene, 2, 2, 205);
	WallX(Scene, 2, 2, 205, true);
	WallX(Scene, 1, 2, 999);
	WallX(Scene, 30.1f, 2, 9);
	WallX(Scene, -31, 2, 9);
	WallX(Scene, 0, 2, 9);
	const auto OneSurface = Build(Scene, Materials);
	bool Passed = Expect(OneSurface && (*OneSurface)(Origin).High == 0xb8bf && (*OneSurface)(Origin).Low == 0xb8bf, "Transparent, out-of-range and origin faces do not mask cover, and a coincident translucent surface counts once.");
	WallX(Scene, 4, 2, 205);
	const auto TwoSurfaces = Build(Scene, Materials);
	Passed &= Expect(TwoSurfaces && (*TwoSurfaces)(Origin).High == 0x949f && (*TwoSurfaces)(Origin).Low == 0x949f, "Separate translucent surfaces multiply visibility before quantization.");
	std::ranges::reverse(Scene);
	const auto Reversed = Build(Scene, Materials);
	Passed &= Expect(Reversed && (*Reversed)(Origin).High == 0x949f && OneSurface && (*OneSurface)(Origin).Low == 0xb8bf, "Partitioning preserves exposure and each built sampler retains its own collision snapshot.");
	return Passed;
}

bool CheckInvalidInputs()
{
	std::vector<Triangle> Scene;
	WallX(Scene, 2, 2, 9);
	for (const u16 MaterialId : {u16(15), u16(66)})
	{
		Scene.back().MaterialId = MaterialId;
		const auto BadMaterial = Build(Scene, Materials);
		if (!Expect(!BadMaterial && BadMaterial.error().Code == BakeError::InvalidMaterial && BadMaterial.error().Index == 1 && BadMaterial.error().MaterialId == MaterialId, "Missing or dynamic static-face material IDs fail before sampling."))
		{
			return false;
		}
	}
	Scene.back().MaterialId = 9;
	Scene[0].Points[1].Y = std::numeric_limits<f32>::quiet_NaN();
	const auto BadFace = Build(Scene, Materials);
	return Expect(!BadFace && BadFace.error().Code == BakeError::InvalidTriangle && BadFace.error().Index == 0, "Nonfinite geometry fails before constructing the ray index.");
}

bool CheckNativePosition()
{
	std::vector<Triangle> Scene;
	WallX(Scene, .8f, 2.f, 9);
	const auto Sampler = Build(Scene, Materials);
	if (!Expect(Sampler.has_value(), "The fractional-position wall fixture builds."))
	{
		return false;
	}
	constexpr BakedNode Nodes[]{
		{{.6f, 0, 0}, 126, 1, 2, {1, NoNode, NoNode, NoNode}},
		{{0, 0, 0}, 126, 3, 4}
	};
	const auto Grid = SerializedGrid::Write(Nodes, {11, 1.f, {}, {1, 0}}, *Sampler);
	if (!Expect(Grid.has_value(), "The cover sampler runs during native export."))
	{
		return false;
	}
	const auto Data = Grid->GetBytes();
	// The second v11 record starts at byte 80. Its cover is followed by the plane.
	return Expect(Data.size() == 104 && Data[93] == 0x80 && Data[94] == 0x8f && Data[95] == 0x80 && Data[96] == 0x8f && Data[97] == 126 && Grid->MapNode(0) == 1, "Cover samples the snapped node at X=1 with the wall to its west, preserving the plane and remap.");
}

bool Run()
{
	bool Passed = CheckMaterials();
	Passed &= CheckOpenAndWall();
	Passed &= CheckTransmissionAndRange();
	Passed &= CheckInvalidInputs();
	Passed &= CheckNativePosition();
	if (Passed)
	{
		std::puts("Arena cover bake checks passed");
	}
	return Passed;
}
} // namespace ArenaCoverBakeTests

