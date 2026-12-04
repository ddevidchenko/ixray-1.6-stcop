#include "WalkGrid.h"
#include "../../xrGame/Multiplayer/ArenaNavigationPackage.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace Multiplayer::ArenaWalkGrid
{
namespace
{
u32 ReadInteger(Bytes Data, std::size_t Offset, u32 Count = 4)
{
	u32 Value = 0;
	for (u32 Byte = 0; Byte < Count; ++Byte)
	{
		Value |= u32(Data[Offset + Byte]) << (8 * Byte);
	}
	return Value;
}

f32 ReadFloat(Bytes Data, std::size_t Offset)
{
	return std::bit_cast<f32>(ReadInteger(Data, Offset));
}
} // namespace

std::expected<Grid, ImportIssue> Grid::Read(Bytes Data)
{
	using namespace ArenaNavigation;
	const auto Identity = ReadGridIdentity(Data);
	if (!Identity)
	{
		return std::unexpected(ImportIssue{ImportError::InvalidHeader});
	}
	const auto Layout = GetGridNodeLayout(ReadInteger(Data, 0));
	Grid Result;
	Result.Guid = Identity->Guid;
	Result.Minimum = {ReadFloat(Data, 16), ReadFloat(Data, 20), ReadFloat(Data, 24)};
	Result.Maximum = {ReadFloat(Data, 28), ReadFloat(Data, 32), ReadFloat(Data, 36)};
	Result.CellSize = ReadFloat(Data, 8);
	const f32 HeightScale = ReadFloat(Data, 12);
	// Match the native row and column lengths. ReadGridIdentity bounded both dimensions.
	Result.Rows = u32(std::floor((Result.Maximum.Z - Result.Minimum.Z) / Result.CellSize + 0.001f + 1.5f));
	Result.Columns = u32(std::floor((Result.Maximum.X - Result.Minimum.X) / Result.CellSize + 0.001f + 1.5f));
	Result.Nodes.resize(Identity->Nodes);
	const u32 LinkMask = (1u << Layout.LinkBits) - 1;
	u32 PreviousCell = 0;
	for (u32 Index = 0; Index < Identity->Nodes; ++Index)
	{
		const auto Record = Data.subspan(GridHeaderSize + std::size_t(Index) * Layout.Size, Layout.Size);
		const u32 PackedCell = ReadInteger(Record, Layout.Size - Layout.XzBytes - 2, Layout.XzBytes);
		const u32 Height = ReadInteger(Record, Layout.Size - 2, 2);
		const Point Position{Result.Minimum.X + f32(PackedCell / Result.Rows) * Result.CellSize, Result.Minimum.Y + (f32(Height) / 65535.f) * HeightScale, Result.Minimum.Z + f32(PackedCell % Result.Rows) * Result.CellSize};
		if (PackedCell >= Result.Rows * Result.Columns || PackedCell < PreviousCell || !ArenaLadders::Finite(Position))
		{
			return std::unexpected(ImportIssue{ImportError::InvalidNodePosition, Index});
		}
		PreviousCell = PackedCell;
		auto& Node = Result.Nodes[Index];
		Node.Position = Position;
		Node.PackedCell = PackedCell;
		for (u32 Slot = 0; Slot < Node.Links.size(); ++Slot)
		{
			const u32 Offset = Slot * Layout.LinkBits;
			const u32 To = (ReadInteger(Record, Offset / 8) >> (Offset % 8)) & LinkMask;
			if (To < Identity->Nodes && To != Index)
			{
				Node.Links[Slot] = To;
				Node.CanLeave = true;
				Result.Nodes[To].CanEnter = true;
			}
		}
	}
	return Result;
}

std::optional<u32> Grid::Project(Point Position, f32 HeightTolerance) const noexcept
{
	if (!ArenaLadders::Finite(Position) || !std::isfinite(HeightTolerance) || HeightTolerance < 0.f)
	{
		return {};
	}
	const f32 HalfCell = CellSize * 0.5f;
	if (Position.X < Minimum.X - HalfCell || Position.X > Maximum.X + HalfCell ||
		Position.Z < Minimum.Z - HalfCell || Position.Z > Maximum.Z + HalfCell)
	{
		return {};
	}
	const f32 Column = std::floor((Position.X - Minimum.X) / CellSize + 0.5f);
	const f32 Row = std::floor((Position.Z - Minimum.Z) / CellSize + 0.5f);
	if (!(Column >= 0.f && Column < f32(Columns) && Row >= 0.f && Row < f32(Rows)))
	{
		return {};
	}
	const u32 Cell = u32(Column) * Rows + u32(Row);
	auto Candidate = std::ranges::lower_bound(Nodes, Cell, {}, &WalkNode::PackedCell);
	std::optional<u32> Best;
	f64 BestDistance = std::numeric_limits<f64>::infinity();
	for (; Candidate != Nodes.end() && Candidate->PackedCell == Cell; ++Candidate)
	{
		const auto Distance = std::abs(f64(Candidate->Position.Y) - Position.Y);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = u32(Candidate - Nodes.begin());
		}
		else if (Distance == BestDistance)
		{
			Best.reset();
		}
	}
	return BestDistance <= HeightTolerance ? Best : std::nullopt;
}

std::expected<std::vector<Visit>, ReachabilityIssue> Grid::FindReachable(xr_span<const u32> Seeds, xr_span<const u32> Excluded) const
{
	if (Seeds.empty())
	{
		return std::unexpected(ReachabilityIssue{ReachabilityError::MissingSeeds});
	}
	std::vector<Visit> Visits(Nodes.size(), Visit::Unreached);
	for (u32 Node : Excluded)
	{
		if (Node >= Visits.size())
		{
			return std::unexpected(ReachabilityIssue{ReachabilityError::InvalidExclusion, Node});
		}
		Visits[Node] = Visit::Excluded;
	}

	std::vector<u32> Pending;
	const auto EnqueueLambda = [&](u32 Node)
	{
		if (Visits[Node] == Visit::Unreached)
		{
			Visits[Node] = Visit::Reached;
			Pending.push_back(Node);
		}
	};
	for (u32 Node : Seeds)
	{
		if (Node >= Visits.size())
		{
			return std::unexpected(ReachabilityIssue{ReachabilityError::InvalidSeed, Node});
		}
		if (Visits[Node] == Visit::Excluded)
		{
			return std::unexpected(ReachabilityIssue{ReachabilityError::ExcludedSeed, Node});
		}
		EnqueueLambda(Node);
	}
	for (std::size_t Index = 0; Index < Pending.size(); ++Index)
	{
		for (u32 Link : Nodes[Pending[Index]].Links)
		{
			if (Link != NoNode)
			{
				EnqueueLambda(Link);
			}
		}
	}
	return Visits;
}
} // namespace Multiplayer::ArenaWalkGrid

