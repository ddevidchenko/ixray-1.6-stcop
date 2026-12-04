#include "NativeGridWriter.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>

namespace Multiplayer::ArenaWalkGrid
{
namespace
{
constexpr f32 PositionEpsilon = 0.001f;
constexpr u16 MaxHeight = std::numeric_limits<u16>::max();

struct PackedPosition
{
	u32 Cell;
	u16 Height;
};

Point DecodePosition(PackedPosition Position, Point Minimum, u32 Rows, f32 CellSize, f32 HeightScale)
{
	return {Minimum.X + f32(Position.Cell / Rows) * CellSize, Minimum.Y + (f32(Position.Height) / MaxHeight) * HeightScale, Minimum.Z + f32(Position.Cell % Rows) * CellSize};
}

void AppendInteger(std::vector<u8>& Bytes, u64 Value, u32 Width)
{
	for (u32 Byte = 0; Byte < Width; ++Byte)
	{
		Bytes.push_back(u8(Value >> (8 * Byte)));
	}
}

void PackLink(xr_span<u8> Record, u32 Slot, u32 Bits, u32 Node)
{
	const u32 Start = Slot * Bits;
	const u32 Shift = Start % 8;
	const u32 Value = Node << Shift;
	for (u32 Byte = 0; Byte < (Bits + Shift + 7) / 8; ++Byte)
	{
		Record[Start / 8 + Byte] |= u8(Value >> (8 * Byte));
	}
}
} // namespace

u32 MaxWritableNodes(u32 Version) noexcept
{
	const auto Layout = ArenaNavigation::GetGridNodeLayout(Version);
	// Version 8 has only one cover band.
	return Version != 8 && Layout.Size ? (1u << Layout.LinkBits) - 1 : 0;
}

std::expected<SerializedGrid, WriteIssue> SerializedGrid::Write(xr_span<const BakedNode> Nodes, const WriteOptions& Options, const CoverSampler& SampleCover)
{
	using namespace ArenaNavigation;
	using enum WriteError;
	const u32 LinkMask = MaxWritableNodes(Options.Version);
	if (!LinkMask)
	{
		return std::unexpected(WriteIssue{UnsupportedVersion});
	}
	if (Nodes.empty() || Nodes.size() > LinkMask)
	{
		return std::unexpected(WriteIssue{InvalidNodeCount});
	}
	if (Options.OutputGuid == xr_array<u64, 2>{} || Options.OutputGuid == Options.SourceGuid)
	{
		return std::unexpected(WriteIssue{InvalidGuid});
	}
	const bool NewGrid = Options.SourceGuid == xr_array<u64, 2>{};
	if (NewGrid ? Options.SourceHash != Digest{} : !IsDigest({Options.SourceHash.data(), Options.SourceHash.size()}))
	{
		return std::unexpected(WriteIssue{InvalidSourceIdentity});
	}
	const f32 CellSize = Options.CellSize;
	if (!std::isfinite(CellSize) || CellSize <= 0.f)
	{
		return std::unexpected(WriteIssue{InvalidCellSize});
	}
	const f32 InverseCell = 1.f / CellSize;
	if (!std::isfinite(InverseCell))
	{
		return std::unexpected(WriteIssue{InvalidCellSize});
	}

	Point Minimum = Nodes.front().Position;
	Point Maximum = Minimum;
	for (u32 Index = 0; Index < Nodes.size(); ++Index)
	{
		const auto& Node = Nodes[Index];
		if (Node.Crouch)
		{
			return std::unexpected(WriteIssue{UnsupportedStance, Index});
		}
		const Point Position = Node.Position;
		if (!ArenaLadders::Finite(Position))
		{
			return std::unexpected(WriteIssue{InvalidPosition, Index});
		}
		for (u32 Target : Node.Links)
		{
			if (Target != NoNode && (Target == Index || Target >= Nodes.size()))
			{
				return std::unexpected(WriteIssue{InvalidLink, Index});
			}
		}
		Minimum = {std::min(Minimum.X, Position.X), std::min(Minimum.Y, Position.Y), std::min(Minimum.Z, Position.Z)};
		Maximum = {std::max(Maximum.X, Position.X), std::max(Maximum.Y, Position.Y), std::max(Maximum.Z, Position.Z)};
	}
	const f32 Width = (Maximum.X - Minimum.X) / CellSize;
	const f32 Depth = (Maximum.Z - Minimum.Z) / CellSize;
	const f32 HeightScale = Maximum.Y - Minimum.Y + PositionEpsilon;
	if (!GridExtentsFit(Width, Depth) || !std::isfinite(HeightScale))
	{
		return std::unexpected(WriteIssue{InvalidBounds});
	}
	const u32 Rows = u32(std::floor(Depth + PositionEpsilon + 1.5f));
	const u32 Columns = u32(std::floor(Width + PositionEpsilon + 1.5f));

	std::vector<PackedPosition> Positions;
	Positions.reserve(Nodes.size());
	for (u32 Index = 0; Index < Nodes.size(); ++Index)
	{
		// Match CNodePositionCompressor's rounding relative to the baked bounds.
		const Point Position = Nodes[Index].Position;
		const f32 X = std::floor((Position.X - Minimum.X) * InverseCell + PositionEpsilon + 0.5f);
		const f32 Z = std::floor((Position.Z - Minimum.Z) * InverseCell + PositionEpsilon + 0.5f);
		const f32 Y = std::floor(MaxHeight * (Position.Y - Minimum.Y) / HeightScale + PositionEpsilon);
		if (!(X >= 0.f && X < f32(Columns) && Z >= 0.f && Z < f32(Rows)) || !std::isfinite(Y))
		{
			return std::unexpected(WriteIssue{InvalidPosition, Index});
		}
		const PackedPosition Packed{u32(X) * Rows + u32(Z), u16(std::clamp(Y, 0.f, f32(MaxHeight)))};
		if (!ArenaLadders::Finite(DecodePosition(Packed, Minimum, Rows, CellSize, HeightScale)))
		{
			return std::unexpected(WriteIssue{InvalidPosition, Index});
		}
		Positions.push_back(Packed);
	}

	std::vector<u32> Order(Nodes.size());
	std::iota(Order.begin(), Order.end(), 0u);
	std::stable_sort(Order.begin(), Order.end(), [&](u32 Left, u32 Right)
					 { return Positions[Left].Cell < Positions[Right].Cell; });

	SerializedGrid Result;
	Result.SourceGuid = Options.SourceGuid;
	Result.SourceHash = Options.SourceHash;
	Result.Guid = Options.OutputGuid;
	Result.OldToNew.resize(Order.size());
	std::vector<u32> CellByHeight(u32(MaxHeight) + 1, NoNode);
	for (u32 Index = 0; Index < Order.size(); ++Index)
	{
		const u32 Source = Order[Index];
		const auto [Cell, Height] = Positions[Source];
		if (CellByHeight[Height] == Cell)
		{
			return std::unexpected(WriteIssue{DuplicatePosition, Source});
		}
		CellByHeight[Height] = Cell;
		Result.OldToNew[Source] = Index;
	}

	const auto Layout = GetGridNodeLayout(Options.Version);
	auto& Data = Result.Data;
	Data.reserve(GridHeaderSize + Nodes.size() * Layout.Size);
	AppendInteger(Data, Options.Version, 4);
	AppendInteger(Data, Nodes.size(), 4);
	for (f32 Field : {CellSize, HeightScale, Minimum.X, Minimum.Y, Minimum.Z, Maximum.X, Maximum.Y, Maximum.Z})
	{
		AppendInteger(Data, std::bit_cast<u32>(Field), 4);
	}
	for (u64 Word : Result.Guid)
	{
		AppendInteger(Data, Word, 8);
	}
	const u32 LinkBytes = Layout.Size - Layout.XzBytes - 8;
	for (u32 Source : Order)
	{
		const auto& Node = Nodes[Source];
		const auto Position = Positions[Source];
		const auto Start = Data.size();
		Data.resize(Start + LinkBytes);
		const auto Links = xr_span<u8>(Data).subspan(Start, LinkBytes);
		for (u32 Slot = 0; Slot < Node.Links.size(); ++Slot)
		{
			const u32 Target = Node.Links[Slot];
			PackLink(Links, Slot, Layout.LinkBits, Target == NoNode ? LinkMask : Result.OldToNew[Target]);
		}
		const auto Cover = SampleCover ? SampleCover(DecodePosition(Position, Minimum, Rows, CellSize, HeightScale))
									   : CoverWords{Node.HighCover, Node.LowCover};
		AppendInteger(Data, Cover.High, 2);
		AppendInteger(Data, Cover.Low, 2);
		AppendInteger(Data, Node.Plane, 2);
		AppendInteger(Data, Position.Cell, Layout.XzBytes);
		AppendInteger(Data, Position.Height, 2);
	}
	return Result;
}

std::optional<u32> SerializedGrid::MapNode(u32 SourceNode) const noexcept
{
	if (SourceNode >= OldToNew.size())
	{
		return {};
	}
	return OldToNew[SourceNode];
}

const char* Describe(WriteError Code)
{
	using enum WriteError;
	switch (Code)
	{
		case UnsupportedVersion:
			return "unsupported native writer version";
		case InvalidNodeCount:
			return "node count exceeds the native link capacity or is empty";
		case InvalidGuid:
			return "output grid needs a fresh nonzero GUID";
		case InvalidSourceIdentity:
			return "source grid GUID and SHA-256 must both be present or both be absent";
		case InvalidCellSize:
			return "cell size cannot be used for native quantization";
		case InvalidBounds:
			return "grid bounds exceed native limits";
		case InvalidPosition:
			return "node position cannot be encoded";
		case DuplicatePosition:
			return "node position collides after native quantization";
		case InvalidLink:
			return "walk link names the current node or an unknown source node";
		case UnsupportedStance:
			return "native level.ai cannot represent crouch stance data";
	}
	return "unknown native writer error";
}
} // namespace Multiplayer::ArenaWalkGrid

