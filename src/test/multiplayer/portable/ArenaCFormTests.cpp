#include "../../../utils/ArenaNavPack/CFormReader.h"

#include <bit>
#include <cstdio>
#include <limits>

namespace ArenaCFormTests
{
using namespace Multiplayer::ArenaCollision;
using Buffer = std::vector<u8>;

struct Face
{
	xr_array<u32, 3> Indices;
	u32 Surface;
};

constexpr Point Vertices[]{
	{-3.f, 1.5f, 4.f},
	{2.f, 1.5f, 7.f},
	{-3.f, 1.5f, 7.f},
	{5.f, -2.f, 2.f},
	{2.f, 1.5f, 4.f},
	{2.f, 4.25f, 7.f},
};
// Surface words include both flags and a nonzero sector as well as a material ID.
constexpr Face Faces[]{
	{{4, 0, 2}, 0x2468d234u},
	{{2, 0, 1}, 0xbeef4000u},
	{{5, 3, 1}, 0xff01bfffu},
};
constexpr Triangle Expected[]{
	{{Vertices[4], Vertices[0], Vertices[2]}, 0x1234},
	{{Vertices[2], Vertices[0], Vertices[1]}, 0},
	{{Vertices[5], Vertices[3], Vertices[1]}, 0x3fff},
};

static bool Expect(bool IsPassed, const char* Description)
{
	if (!IsPassed)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return IsPassed;
}

static void PutWord(Buffer& File, u32 Value)
{
	for (u32 Shift = 0; Shift < 32; Shift += 8)
	{
		File.push_back(static_cast<u8>(Value >> Shift));
	}
}

static Buffer Header(u32 Version, u32 VertexCount, u32 FaceCount)
{
	Buffer File;
	PutWord(File, Version);
	PutWord(File, VertexCount);
	PutWord(File, FaceCount);
	for (f32 Coordinate : {-3.f, -2.f, 2.f, 5.f, 4.25f, 7.f})
	{
		PutWord(File, std::bit_cast<u32>(Coordinate));
	}
	return File;
}

static Buffer Mesh(u32 Version, xr_span<const Point> Points, xr_span<const Face> Records)
{
	auto File = Header(Version, u32(Points.size()), u32(Records.size()));
	for (const auto& Vertex : Points)
	{
		PutWord(File, std::bit_cast<u32>(Vertex.X));
		PutWord(File, std::bit_cast<u32>(Vertex.Y));
		PutWord(File, std::bit_cast<u32>(Vertex.Z));
	}
	for (const auto& Face : Records)
	{
		for (u32 Index : Face.Indices)
		{
			PutWord(File, Index);
		}
		PutWord(File, Face.Surface);
	}
	return File;
}

static Buffer Descriptor(u32 VertexCount = 6, u32 FaceCount = 3, u32 PartCount = 2)
{
	auto File = Header(5, VertexCount, FaceCount);
	PutWord(File, PartCount);
	return File;
}

static bool HasExpectedFaces(const std::expected<std::vector<Triangle>, Issue>& Result)
{
	if (!Result || Result->size() != std::size(Expected))
	{
		return false;
	}
	for (std::size_t Index = 0; Index < Result->size(); ++Index)
	{
		const auto& Actual = (*Result)[Index];
		const auto& Face = Expected[Index];
		if (Actual.MaterialId != Face.MaterialId)
		{
			return false;
		}
		for (std::size_t Corner = 0; Corner < Face.Points.size(); ++Corner)
		{
			const auto A = Actual.Points[Corner];
			const auto B = Face.Points[Corner];
			if (A.X != B.X || A.Y != B.Y || A.Z != B.Z)
			{
				return false;
			}
		}
	}
	return true;
}

static bool CheckParity()
{
	bool Passed = Expect(HasExpectedFaces(ReadCForm(Mesh(4, Vertices, Faces))), "Regular CForm preserves exact winding, world coordinates, and the 14-bit material IDs.");
	const Buffer Parts[]{Mesh(6, xr_span(Vertices).first(2), xr_span(Faces).first(1)), Mesh(6, xr_span(Vertices).subspan(2), xr_span(Faces).subspan(1))};
	std::vector<u32> Requested;
	const auto Split = ReadCForm(Descriptor(), [&](u32 Part)
								 {
		Requested.push_back(Part);
		return Part < std::size(Parts) ? Parts[Part] : Buffer{}; });
	Passed &= Expect(Requested == std::vector<u32>{0, 1}, "The split reader requests each zero-based part exactly once in order.");
	Passed &= Expect(HasExpectedFaces(Split), "Split CForm resolves references to earlier and later parts and preserves the same triangles and materials.");
	const Buffer SeparateParts[]{Mesh(6, {}, Faces), Mesh(6, Vertices, {})};
	Passed &= Expect(HasExpectedFaces(ReadCForm(Descriptor(), [&](u32 Part)
												{ return SeparateParts[Part]; })),
					 "Faces and vertices can occupy separate parts because the engine splits the two arrays independently.");
	auto MixedParts = std::to_array(Parts);
	MixedParts[1][0] = 4;
	Passed &= Expect(HasExpectedFaces(ReadCForm(Descriptor(), [&](u32 Part)
												{ return MixedParts[Part]; })),
					 "The split reader accepts a regular-version data part like the engine's part loader.");
	return Passed;
}
static bool HasIssue(const std::expected<std::vector<Triangle>, Issue>& Result, Error Code, std::optional<u32> Part = {})
{
	return !Result && Result.error().Code == Code && Result.error().Part == Part;
}

static bool CheckBadInputs()
{
	bool Passed = Expect(HasIssue(ReadCForm(Header(7, 0, 0)), Error::InvalidDescriptor), "An unknown root version cannot expose geometry.");
	Passed &= Expect(HasIssue(ReadCForm(Mesh(6, Vertices, Faces)), Error::InvalidDescriptor), "A split data part is invalid as the main CForm.");
	const auto SplitHeader = Descriptor();
	Passed &= Expect(HasIssue(ReadCForm(xr_span(SplitHeader).first(39)), Error::InvalidDescriptor), "A truncated descriptor cannot declare a part list.");
	Passed &= Expect(HasIssue(ReadCForm(Descriptor(6, 3, 0)), Error::InvalidDescriptor), "A split descriptor requires at least one part.");
	Passed &= Expect(HasIssue(ReadCForm(Header(4, std::numeric_limits<u32>::max(), std::numeric_limits<u32>::max())), Error::InvalidSize), "An impossible regular mesh size is rejected before trusting its counts.");
	auto Trailing = Mesh(4, Vertices, Faces);
	Trailing.push_back(0);
	Passed &= Expect(HasIssue(ReadCForm(Trailing), Error::InvalidSize), "A regular mesh must consume the complete payload.");
	const auto First = Mesh(6, xr_span(Vertices).first(2), {});
	Buffer Second;
	const auto ReadPartLambda = [&](u32 Part)
	{ return Part == 0 ? First : Second; };
	Passed &= Expect(HasIssue(ReadCForm(Descriptor(), ReadPartLambda), Error::MissingPart, 1), "A missing second part identifies its file and yields no geometry.");
	Second = Mesh(5, xr_span(Vertices).subspan(2), Faces);
	Passed &= Expect(HasIssue(ReadCForm(Descriptor(), ReadPartLambda), Error::InvalidVersion, 1), "A split descriptor cannot masquerade as a data part.");
	Second[0] = 6;
	Second.pop_back();
	Passed &= Expect(HasIssue(ReadCForm(Descriptor(), ReadPartLambda), Error::InvalidSize, 1), "A truncated part is identified before any geometry is published.");
	const Face Invalid[]{{{0, 6, 1}, 0}};
	Second = Mesh(6, xr_span(Vertices).subspan(2), Invalid);
	Passed &= Expect(HasIssue(ReadCForm(Descriptor(6, 1), ReadPartLambda), Error::InvalidIndex, 1), "An index equal to the flattened vertex count is invalid.");
	Second = Mesh(6, xr_span(Vertices).subspan(2), Faces);
	Passed &= Expect(HasIssue(ReadCForm(Descriptor(7), ReadPartLambda), Error::CountMismatch), "The descriptor must account for the exact combined vertex count.");
	Passed &= Expect(HasIssue(ReadCForm(Descriptor(6, 2), ReadPartLambda), Error::CountMismatch, 1), "Part counts must stay within the descriptor's triangle total.");
	const Point BadVertices[]{{std::numeric_limits<f32>::infinity(), 0, 0}, Vertices[0], Vertices[1], Vertices[2]};
	const Face Valid[]{{{1, 2, 3}, 0}};
	Passed &= Expect(HasIssue(ReadCForm(Mesh(4, BadVertices, Valid)), Error::InvalidVertex), "A nonfinite coordinate invalidates the vertex buffer even when no face uses it.");
	return Passed;
}

bool Run()
{
	bool Passed = CheckParity();
	Passed &= CheckBadInputs();
	if (Passed)
	{
		std::puts("Arena CForm checks passed");
	}
	return Passed;
}
} // namespace ArenaCFormTests

