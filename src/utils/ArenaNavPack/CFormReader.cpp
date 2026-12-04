#include "CFormReader.h"
#include "../../xrGame/Multiplayer/ArenaNavigationPackage.h"

#include <algorithm>
#include <bit>

namespace Multiplayer::ArenaCollision
{
namespace
{
using ArenaNavigation::CollisionHeaderSize;

constexpr u32 RegularVersion = 4;
constexpr u32 PartVersion = 6;
constexpr std::size_t VertexSize = 3 * sizeof(f32);
constexpr std::size_t FaceSize = 4 * sizeof(u32);
// The material occupies the low 14 bits of the CDB::TRI surface word.
constexpr u32 MaterialMask = (1u << 14) - 1;

struct Counts
{
	u32 Vertices;
	u32 Faces;
};

struct IndexedFace
{
	xr_array<u32, 3> Indices;
	u16 MaterialId;
};

struct Mesh
{
	std::vector<Point> Vertices;
	std::vector<IndexedFace> Faces;
};

u32 ReadWord(Bytes Data, std::size_t Offset)
{
	u32 Value = 0;
	for (u32 Byte = 0; Byte < sizeof(Value); ++Byte)
	{
		Value |= u32(Data[Offset + Byte]) << (8 * Byte);
	}
	return Value;
}

Counts ReadCounts(Bytes Data)
{
	return {ReadWord(Data, 4), ReadWord(Data, 8)};
}

std::optional<Error> AppendMesh(Bytes Data, Counts Total, Mesh& Geometry)
{
	if (Data.size() < CollisionHeaderSize)
	{
		return Error::InvalidSize;
	}
	const u32 Version = ReadWord(Data, 0);
	if (Version != RegularVersion && Version != PartVersion)
	{
		return Error::InvalidVersion;
	}
	const auto Part = ReadCounts(Data);
	const u64 FacesOffset = CollisionHeaderSize + u64(Part.Vertices) * VertexSize;
	if (Data.size() != FacesOffset + u64(Part.Faces) * FaceSize)
	{
		return Error::InvalidSize;
	}
	if (u64(Geometry.Vertices.size()) + Part.Vertices > Total.Vertices || u64(Geometry.Faces.size()) + Part.Faces > Total.Faces)
	{
		return Error::CountMismatch;
	}
	for (std::size_t Offset = CollisionHeaderSize; Offset < FacesOffset; Offset += VertexSize)
	{
		const Point Vertex{
			std::bit_cast<f32>(ReadWord(Data, Offset)),
			std::bit_cast<f32>(ReadWord(Data, Offset + 4)),
			std::bit_cast<f32>(ReadWord(Data, Offset + 8)),
		};
		if (!ArenaLadders::Finite(Vertex))
		{
			return Error::InvalidVertex;
		}
		Geometry.Vertices.push_back(Vertex);
	}
	for (std::size_t Offset = static_cast<std::size_t>(FacesOffset); Offset < Data.size(); Offset += FaceSize)
	{
		const IndexedFace Face{
			{ReadWord(Data, Offset), ReadWord(Data, Offset + 4), ReadWord(Data, Offset + 8)},
			u16(ReadWord(Data, Offset + 12) & MaterialMask),
		};
		if (std::ranges::any_of(Face.Indices, [Total](u32 Index)
								{ return Index >= Total.Vertices; }))
		{
			return Error::InvalidIndex;
		}
		Geometry.Faces.push_back(Face);
	}
	return {};
}
} // namespace

std::expected<std::vector<Triangle>, Issue> ReadCForm(Bytes Main, const PartReader& ReadPart)
{
	const auto PartCount = ArenaNavigation::ReadCollisionParts(Main);
	if (!PartCount)
	{
		return std::unexpected(Issue{Error::InvalidDescriptor, {}});
	}
	const auto Total = ReadCounts(Main);
	Mesh Geometry;
	if (*PartCount == 0)
	{
		if (const auto Problem = AppendMesh(Main, Total, Geometry))
		{
			return std::unexpected(Issue{*Problem, {}});
		}
	}
	for (u32 Part = 0; Part < *PartCount; ++Part)
	{
		const auto Data = ReadPart ? ReadPart(Part) : std::vector<u8>{};
		if (Data.empty())
		{
			return std::unexpected(Issue{Error::MissingPart, Part});
		}
		if (const auto Problem = AppendMesh(Data, Total, Geometry))
		{
			return std::unexpected(Issue{*Problem, Part});
		}
	}
	if (Geometry.Vertices.size() != Total.Vertices || Geometry.Faces.size() != Total.Faces)
	{
		return std::unexpected(Issue{Error::CountMismatch, {}});
	}

	// CFormIO concatenates the arrays independently. All face indices address the combined vertex buffer.
	std::vector<Triangle> Result;
	Result.reserve(Geometry.Faces.size());
	for (const auto& Face : Geometry.Faces)
	{
		const auto [First, Second, Third] = Face.Indices;
		Result.push_back({{Geometry.Vertices[First], Geometry.Vertices[Second], Geometry.Vertices[Third]}, Face.MaterialId});
	}
	return Result;
}

const char* Describe(Error Code)
{
	switch (Code)
	{
		case Error::InvalidDescriptor:
			return "invalid static collision descriptor";
		case Error::MissingPart:
			return "missing static collision part";
		case Error::InvalidVersion:
			return "unsupported static collision part version";
		case Error::InvalidSize:
			return "static collision size does not match its header";
		case Error::InvalidVertex:
			return "nonfinite static collision vertex";
		case Error::InvalidIndex:
			return "face index outside the combined collision vertices";
		case Error::CountMismatch:
			return "static collision totals do not match the descriptor";
	}
	return "invalid static collision";
}
} // namespace Multiplayer::ArenaCollision

