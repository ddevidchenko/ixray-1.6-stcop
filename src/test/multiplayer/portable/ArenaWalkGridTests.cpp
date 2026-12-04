#include "../../../utils/ArenaNavPack/WalkGrid.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <limits>

namespace ArenaWalkGridTests
{
using namespace Multiplayer::ArenaWalkGrid;
using Buffer = std::vector<u8>;

struct Layout
{
	u32 Version, RecordSize, LinkBits, XzBytes;
};

constexpr Layout Layouts[]{{8, 21, 23, 3}, {10, 23, 23, 3}, {11, 24, 25, 3}, {13, 25, 26, 4}};

struct Record
{
	u32 PackedCell, Height;
	xr_array<u32, 4> Links{NoNode, NoNode, NoNode, NoNode};
};

// Two layers at the first two cells, a directed lower route, and two isolated cells.
constexpr Record Records[]{
	{0, 0, {NoNode, 0, 2, NoNode}},
	{0, 65535, {NoNode, 3, NoNode, NoNode}},
	{4, 16384, {NoNode, NoNode, 4, NoNode}},
	{4, 65535, {1, NoNode, NoNode, NoNode}},
	{8, 32768, {NoNode, NoNode, 8, 2}},
	{12, 32768},
	{513, 49151},
};

static bool Expect(bool IsPassed, const char* Description)
{
	if (!IsPassed)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return IsPassed;
}

static void Put(Buffer& Bytes, u32 Value, u32 Count = 4)
{
	for (u32 Byte = 0; Byte < Count; ++Byte)
	{
		Bytes.push_back(static_cast<u8>(Value >> (8 * Byte)));
	}
}

static Buffer NativeGrid(Layout Format, xr_span<const Record> Nodes = Records, f32 MaxX = 120.f)
{
	Buffer Bytes;
	Put(Bytes, Format.Version);
	Put(Bytes, u32(Nodes.size()));
	for (f32 Field : {1.f, 4.f, -20.f, -3.f, 10.f, MaxX, 1.f, 13.f})
	{
		Put(Bytes, std::bit_cast<u32>(Field));
	}
	for (u32 Field : {0x42u, 0u, 0x27u, 0u})
	{
		Put(Bytes, Field);
	}
	for (const auto& Node : Nodes)
	{
		Buffer RecordBytes(Format.RecordSize - Format.XzBytes - 2, 0xff);
		for (u32 Slot = 0; Slot < Node.Links.size(); ++Slot)
		{
			for (u32 Bit = 0; Bit < Format.LinkBits; ++Bit)
			{
				const u32 Offset = Slot * Format.LinkBits + Bit;
				if (!(Node.Links[Slot] & (1u << Bit)))
				{
					RecordBytes[Offset / 8] &= u8(~(1u << (Offset % 8)));
				}
			}
		}
		Put(RecordBytes, Node.PackedCell, Format.XzBytes);
		Put(RecordBytes, Node.Height, 2);
		Bytes.insert(Bytes.end(), RecordBytes.begin(), RecordBytes.end());
	}
	return Bytes;
}

static bool CheckImport()
{
	bool Passed = true;
	for (const Layout Format : Layouts)
	{
		const auto Grid = Grid::Read(NativeGrid(Format));
		if (!Expect(Grid.has_value(), "The supported authored grid format must import."))
		{
			Passed = false;
			continue;
		}
		Passed &= Expect(Grid->GetGuid() == xr_array<u64, 2>{0x42, 0x27}, "The imported grid retains its GUID for authoring validation.");
		const auto Nodes = Grid->GetNodes();
		if (!Expect(Nodes.size() == std::size(Records), "Native node IDs and count must survive import."))
		{
			Passed = false;
			continue;
		}
		Passed &= Expect(Nodes[0].Position.X == -20.f && Nodes[0].Position.Y == -3.f && Nodes[0].Position.Z == 10.f && Nodes[1].Position.Y == 1.f && Nodes[6].PackedCell == 513 && Nodes[6].Position.X == 108.f && Nodes[6].Position.Z == 11.f, "Stacked heights and a multi-byte XZ index must decode in native world coordinates.");
		Passed &= Expect(Nodes[0].Links == xr_array<u32, 4>{NoNode, NoNode, 2, NoNode} && Nodes[1].Links == xr_array<u32, 4>{NoNode, 3, NoNode, NoNode} && Nodes[3].Links == xr_array<u32, 4>{1, NoNode, NoNode, NoNode} && Nodes[4].Links == xr_array<u32, 4>{NoNode, NoNode, NoNode, 2}, "All four directional slots must preserve graph IDs and normalize absent, self and out-of-range links.");
		Passed &= Expect(!Nodes[0].CanEnter && Nodes[0].CanLeave && Nodes[2].CanEnter && Nodes[2].CanLeave && !Nodes[6].CanEnter && !Nodes[6].CanLeave, "The ladder landing view is derived from the same directed links.");
	}
	return Passed;
}

static bool CheckProjection(const Grid& Grid)
{
	bool Passed = Expect(Grid.Project({-20.f, -2.9f, 10.f}, .2f) == 0 && Grid.Project({-20.f, 1.1f, 10.f}, .2f) == 1, "Projection must resolve separate floors in the same XZ cell.");
	Passed &= Expect(Grid.Project({-19.51f, -3.f, 10.f}, 0.f) == 0 && Grid.Project({-19.5f, -2.f, 10.f}, .001f) == 2, "Horizontal projection uses the native half-cell rounding.");
	Passed &= Expect(!Grid.Project({-20.f, -1.f, 10.f}, 2.f) && !Grid.Project({-20.f, 0.f, 10.f}, .2f), "An equidistant floor or a height outside tolerance cannot select a layer.");
	Passed &= Expect(!Grid.Project({-21.f, -3.f, 14.f}, 0.f) && !Grid.Project({-20.f, -3.f, 11.f}, .2f), "Off-grid axes and empty cells cannot wrap into another packed cell or borrow its node.");
	Passed &= Expect(!Grid.Project({std::numeric_limits<f32>::infinity(), -3.f, 10.f}, .2f) && !Grid.Project({-20.f, -3.f, 10.f}, -1.f), "Projection rejects nonfinite points and invalid tolerances.");
	const Record Edge[]{{560, 0}};
	const auto FractionalBounds = Multiplayer::ArenaWalkGrid::Grid::Read(NativeGrid(Layouts[3], Edge, 119.75f));
	Passed &= Expect(FractionalBounds && FractionalBounds->Project({120.f, -3.f, 10.f}, 0.f) == 0 && !FractionalBounds->Project({120.375f, -3.f, 10.f}, 0.f), "The half-cell box bounds still constrain projection when a rounded cell extends past them.");
	return Passed;
}

static bool CheckReachability(const Grid& Grid)
{
	constexpr u32 Lower[]{0};
	const auto LowerRoute = Grid.FindReachable(Lower);
	bool Passed = Expect(LowerRoute && std::ranges::equal(*LowerRoute, xr_array{Visit::Reached, Visit::Unreached, Visit::Reached, Visit::Unreached, Visit::Reached, Visit::Unreached, Visit::Unreached}), "The lower seed can reach its authored rise and steps only.");
	constexpr u32 HighThenLow[]{1, 0, 0};
	const auto Both = Grid.FindReachable(HighThenLow);
	Passed &= Expect(Both && std::ranges::equal(*Both, xr_array{Visit::Reached, Visit::Reached, Visit::Reached, Visit::Reached, Visit::Reached, Visit::Unreached, Visit::Unreached}), "Independent seeds can cover two floors without reaching disconnected cells.");
	constexpr u32 LastLower[]{4};
	const auto Reverse = Grid.FindReachable(LastLower);
	Passed &= Expect(Reverse && Reverse->size() == std::size(Records) && (*Reverse)[2] == Visit::Reached && (*Reverse)[0] == Visit::Unreached, "A one-way link must remain one-way.");
	constexpr u32 Forbidden[]{2};
	const auto Restricted = Grid.FindReachable(Lower, Forbidden);
	Passed &= Expect(Restricted && Restricted->size() == std::size(Records) && (*Restricted)[0] == Visit::Reached && (*Restricted)[2] == Visit::Excluded && (*Restricted)[4] == Visit::Unreached, "An excluded cell cannot connect a seed to a required destination.");
	const auto NoSeeds = Grid.FindReachable({});
	Passed &= Expect(!NoSeeds && NoSeeds.error().Code == ReachabilityError::MissingSeeds, "Reachability requires a seed.");
	constexpr u32 OutOfRange[]{7};
	const auto BadSeed = Grid.FindReachable(OutOfRange);
	Passed &= Expect(!BadSeed && BadSeed.error().Code == ReachabilityError::InvalidSeed && BadSeed.error().Node == 7, "An unknown seed is reported with its ID.");
	const auto BadExclusion = Grid.FindReachable(Lower, OutOfRange);
	Passed &= Expect(!BadExclusion && BadExclusion.error().Code == ReachabilityError::InvalidExclusion && BadExclusion.error().Node == 7, "An unknown exclusion is reported with its ID.");
	const auto BlockedSeed = Grid.FindReachable(Forbidden, Forbidden);
	Passed &= Expect(!BlockedSeed && BlockedSeed.error().Code == ReachabilityError::ExcludedSeed && BlockedSeed.error().Node == 2, "A seed in the forbidden set must fail.");
	return Passed;
}

static bool CheckInvalidImport()
{
	auto Data = NativeGrid(Layouts[3]);
	const auto Short = Grid::Read(xr_span(Data).first(Data.size() - 1));
	bool Passed = Expect(!Short && Short.error().Code == ImportError::InvalidHeader, "A truncated record is rejected.");
	auto BadNodes = std::to_array(Records);
	BadNodes[6].PackedCell = 564;
	const auto Outside = Grid::Read(NativeGrid(Layouts[3], BadNodes));
	Passed &= Expect(!Outside && Outside.error().Code == ImportError::InvalidNodePosition && Outside.error().Node == 6, "An out-of-bounds XZ identifies the offending native node.");
	BadNodes[6].PackedCell = 0;
	const auto Unsorted = Grid::Read(NativeGrid(Layouts[3], BadNodes));
	Passed &= Expect(!Unsorted && Unsorted.error().Code == ImportError::InvalidNodePosition && Unsorted.error().Node == 6, "An unsorted node cannot poison the column lookup.");
	return Passed;
}

bool Run()
{
	bool Passed = CheckImport();
	Passed &= CheckInvalidImport();
	const auto Grid = Grid::Read(NativeGrid(Layouts[2]));
	if (Expect(Grid.has_value(), "The projection and reachability fixture must import."))
	{
		Passed &= CheckProjection(*Grid);
		Passed &= CheckReachability(*Grid);
	}
	else
	{
		Passed = false;
	}
	if (Passed)
	{
		std::puts("Arena walk grid checks passed");
	}
	return Passed;
}
} // namespace ArenaWalkGridTests

