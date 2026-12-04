#include "../../../utils/ArenaNavPack/Annotations.h"
#include "../../../utils/ArenaNavPack/NativeGridWriter.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace ArenaNativeGridWriterTests
{
using namespace Multiplayer::ArenaWalkGrid;
namespace Annotations = Multiplayer::ArenaAnnotations;
namespace Navigation = Multiplayer::ArenaNavigation;

constexpr BakedNode Nodes[]{
	{{118, 1, -7}, 0x0576, 0xfedc, 0x9876, {NoNode, 2, 3, NoNode}},
	{{-10, 1, -7}, 0x007e, 0x0123, 0x4567, {NoNode, NoNode, NoNode, 0}},
	{{-10, -3, -7}, 0x0576, 0x3210, 0x7654, {3, 0, NoNode, NoNode}},
	{{-10, -1, -5}, 0x007e, 0x2468, 0xace0},
};
constexpr auto SourceHash = []
{
	Navigation::Digest Hash{};
	Hash.fill('a');
	return Hash;
}();
constexpr WriteOptions Options{11, 1.f, {0x42, 0x27}, {0x1122334455667788, 0x99aabbccddeeff00}, SourceHash};
constexpr u32 OldToNew[]{3, 0, 1, 2};

struct Layout
{
	u32 Version;
	u32 MaxNodes;
	xr_string_view Hex;
};

// Native little-endian header followed by records in cell order. Each record
// contains all four packed slots, then high, low, plane, XZ and Y.
constexpr Layout Layouts[]{
	{10, 8388607, "0a000000040000000000803f31088040000020c1000040c00000e0c00000ec420000803f0000a0c0887766554433221100ffeeddccbbaa99"
				  "ffffffffffffffff7f000000230167457e00000000eeff"
				  "0200800100c0ffffffffff0f1032547676050000000000"
				  "ffffffffffffffffffffff0f6824e0ac7e00020000f77f"
				  "ffffff0000800000e0ffff0fdcfe76987605800100eeff"},
	{11, 33554431, "0b000000040000000000803f31088040000020c1000040c00000e0c00000ec420000803f0000a0c0887766554433221100ffeeddccbbaa99"
				   "ffffffffffffffffff1f000000230167457e00000000eeff"
				   "020000060000fcffffffffff0f1032547676050000000000"
				   "ffffffffffffffffffffffff0f6824e0ac7e00020000f77f"
				   "ffffff030000080000f8ffff0fdcfe76987605800100eeff"},
	{13, 67108863, "0d000000040000000000803f31088040000020c1000040c00000e0c00000ec420000803f0000a0c0887766554433221100ffeeddccbbaa99"
				   "ffffffffffffffffffff000000230167457e0000000000eeff"
				   "0200000c0000f0ffffffffffff103254767605000000000000"
				   "ffffffffffffffffffffffffff6824e0ac7e0002000000f77f"
				   "ffffff070000200000c0ffffffdcfe7698760580010000eeff"},
};

static bool Expect(bool Passed, const char* Description)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Passed;
}

static bool MatchesHex(Bytes Output, xr_string_view Expected)
{
	if (Output.size() * 2 != Expected.size())
	{
		return false;
	}
	for (const u8 Byte : Output)
	{
		unsigned Value = 0;
		const auto Parsed = std::from_chars(Expected.data(), Expected.data() + 2, Value, 16);
		if (Parsed.ec != std::errc{} || Parsed.ptr != Expected.data() + 2 || Value != Byte)
		{
			return false;
		}
		Expected.remove_prefix(2);
	}
	return true;
}

static bool CheckFormats()
{
	bool Passed = true;
	for (const auto& Layout : Layouts)
	{
		auto Settings = Options;
		Settings.Version = Layout.Version;
		Passed &= Expect(MaxWritableNodes(Layout.Version) == Layout.MaxNodes, "Capacity must reserve the all-ones link index.");
		const auto Output = SerializedGrid::Write(Nodes, Settings);
		if (!Expect(Output.has_value(), "Versions 10, 11 and 13 must write a native grid."))
		{
			Passed = false;
			continue;
		}
		const Bytes OutputBytes = Output->GetBytes();
		Passed &= Expect(MatchesHex(OutputBytes, Layout.Hex), "Native bytes must match the independent format fixture, including packed planes, both cover bands and link sentinels.");
		Passed &= Expect(std::ranges::equal(Output->GetOldToNew(), OldToNew), "Stable cell sorting gives every source ID its exact output ID.");
		const auto Repeated = SerializedGrid::Write(Nodes, Settings);
		Passed &= Expect(Repeated && std::ranges::equal(OutputBytes, Repeated->GetBytes()), "Identical nodes and options produce identical bytes.");
		Settings.OutputGuid = {7, 9};
		const auto NewBuild = SerializedGrid::Write(Nodes, Settings);
		Passed &= Expect(NewBuild && NewBuild->GetBytes().size() == OutputBytes.size() && std::ranges::equal(OutputBytes.first(40), NewBuild->GetBytes().first(40)) && std::ranges::equal(OutputBytes.subspan(56), NewBuild->GetBytes().subspan(56)) && Navigation::Sha256(OutputBytes) != Navigation::Sha256(NewBuild->GetBytes()), "A fresh GUID changes the native identity while keeping geometry, cover and topology stable.");

		const auto Reloaded = Grid::Read(OutputBytes);
		if (!Expect(Reloaded && Reloaded->GetNodes().size() == std::size(Nodes), "The portable native grid reader must accept the serialized grid."))
		{
			Passed = false;
			continue;
		}
		Passed &= Expect(Reloaded->GetGuid() == Options.OutputGuid, "Reloaded grid carries the emitted GUID.");
		const auto ReadNodes = Reloaded->GetNodes();
		for (u32 Source = 0; Source < std::size(Nodes); ++Source)
		{
			const auto& Before = Nodes[Source];
			const auto& After = ReadNodes[OldToNew[Source]];
			Passed &= Expect(After.Position.X == Before.Position.X && After.Position.Z == Before.Position.Z && std::abs(After.Position.Y - Before.Position.Y) <= 4.001f / 65535.f, "Native world positions survive within one vertical quantization step.");
			for (u32 Slot = 0; Slot < Before.Links.size(); ++Slot)
			{
				const u32 Target = Before.Links[Slot];
				Passed &= Expect(After.Links[Slot] == (Target == NoNode ? NoNode : OldToNew[Target]), "Every directed slot follows the same source-to-output permutation.");
			}
		}
		constexpr u32 Lower[]{1};
		const auto Reachable = Reloaded->FindReachable(Lower);
		Passed &= Expect(Reachable && std::ranges::equal(*Reachable, xr_array{Visit::Unreached, Visit::Reached, Visit::Reached, Visit::Reached}), "Walking reachability remains separate from the stacked traversal endpoint.");
		const auto Truncated = Grid::Read(OutputBytes.first(OutputBytes.size() - 1));
		Passed &= Expect(!Truncated && Truncated.error().Code == ImportError::InvalidHeader, "A shorter native record fails the portable loader.");
		const auto RecordSize = (OutputBytes.size() - 56) / std::size(Nodes);
		std::vector<u8> Unsorted(OutputBytes.begin(), OutputBytes.end());
		std::swap_ranges(Unsorted.begin() + 56 + 2 * RecordSize, Unsorted.begin() + 56 + 3 * RecordSize, Unsorted.begin() + 56 + 3 * RecordSize);
		const auto InvalidOrder = Grid::Read(Unsorted);
		Passed &= Expect(!InvalidOrder && InvalidOrder.error().Code == ImportError::InvalidNodePosition && InvalidOrder.error().Node == 3, "The portable loader rejects a valid-sized grid with decreasing packed XZ.");
	}
	return Passed;
}

static bool CheckInvalidInputs()
{
	const auto Rejects = [](xr_span<const BakedNode> Input, const WriteOptions& Settings, WriteError Error, u32 Node = NoNode)
	{
		const auto Output = SerializedGrid::Write(Input, Settings);
		return !Output && Output.error().Code == Error && Output.error().Node == Node;
	};
	auto Settings = Options;
	Settings.Version = 8;
	bool Passed = Expect(MaxWritableNodes(8) == 0 && Rejects(Nodes, Settings, WriteError::UnsupportedVersion), "Version 8 is read-only because it cannot store independent low cover.");
	Settings.Version = 12;
	Passed &= Expect(Rejects(Nodes, Settings, WriteError::UnsupportedVersion), "An unknown native writer version is rejected.");
	Settings = Options;
	Passed &= Expect(Rejects({}, Settings, WriteError::InvalidNodeCount), "An empty graph cannot be published.");
	Settings.OutputGuid = Settings.SourceGuid;
	Passed &= Expect(Rejects(Nodes, Settings, WriteError::InvalidGuid), "A rebuild may not reuse the source GUID.");
	Settings.OutputGuid = {};
	Passed &= Expect(Rejects(Nodes, Settings, WriteError::InvalidGuid), "A candidate needs a nonzero GUID.");
	Settings = Options;
	Settings.SourceHash = {};
	Passed &= Expect(Rejects(Nodes, Settings, WriteError::InvalidSourceIdentity), "A rebuild source GUID must have its exact grid hash.");
	Settings = Options;
	Settings.SourceGuid = {};
	Passed &= Expect(Rejects(Nodes, Settings, WriteError::InvalidSourceIdentity), "A fresh bake without a source GUID cannot carry a source hash.");
	Settings = Options;
	for (const f32 CellSize : {0.f, -1.f, std::numeric_limits<f32>::infinity(), std::numeric_limits<f32>::quiet_NaN(), std::numeric_limits<f32>::denorm_min()})
	{
		Settings.CellSize = CellSize;
		Passed &= Expect(Rejects(Nodes, Settings, WriteError::InvalidCellSize), "Cell size must be finite and positive.");
	}
	Settings = Options;
	xr_array Invalid{Nodes[0], Nodes[1], Nodes[2], Nodes[3]};
	for (const u32 Link : {0u, 4u, 0x7fffffu, 0xfffffffeu})
	{
		Invalid[0].Links[1] = Link;
		Passed &= Expect(Rejects(Invalid, Settings, WriteError::InvalidLink, 0), "Self links, unknown links and packed sentinels supplied as source IDs fail.");
	}
	Invalid[0] = Nodes[0];
	Invalid[3].Position.Y = std::numeric_limits<f32>::quiet_NaN();
	Passed &= Expect(Rejects(Invalid, Settings, WriteError::InvalidPosition, 3), "A nonfinite source node fails with its source ID.");
	Invalid[3] = Nodes[3];
	Invalid[0].Position.X = 10000000.f;
	Passed &= Expect(Rejects(Invalid, Settings, WriteError::InvalidBounds), "Extents larger than the native loader's packed grid limit fail before conversion.");
	Invalid[0] = Nodes[0];
	Invalid[2].Position = {-9.99f, .9999999f, -7.f};
	Passed &= Expect(Rejects(Invalid, Settings, WriteError::DuplicatePosition, 2), "Distinct source positions that collapse to the same packed cell and height are ambiguous.");
	return Passed;
}

static bool CheckDependentNodes()
{
	const auto Written = SerializedGrid::Write(Nodes, Options);
	if (!Expect(Written.has_value(), "An unsorted bake is needed to exercise dependent node remapping."))
	{
		return false;
	}
	// The source stamp identifies the graph whose node IDs are used in these records.
	const std::string Text = std::string("arena_annotations 1\nmap fixture 1.0 stalker-v1\ngrid 42 27 ") +
							 std::string(SourceHash.data(), SourceHash.size()) +
							 "\nbounds -20 -4 -10 120 2 -4\n"
							 "link ladder clmbl#0 up 2 1 4.5\n"
							 "link ladder clmbl#0 down 1 2 4.5\n"
							 "area cover cover -11 -4 -8 -9 2 -6 2 1\n"
							 "area avoid avoid 117 0 -8 119 2 -6 0\n"
							 "area arena arena -11 -4 -8 119 2 -4\n";
	xr_array<WalkNode, std::size(Nodes)> SourceNodes{};
	for (u32 Index = 0; Index < SourceNodes.size(); ++Index)
	{
		SourceNodes[Index].Position = Nodes[Index].Position;
	}
	const auto Authored = Annotations::Validate(Text, {"fixture", "1.0", Options.SourceGuid, SourceHash}, SourceNodes, [&](xr_string_view Name, const WalkNode& Lower, const WalkNode& Upper)
												{
			using enum Multiplayer::ArenaLadders::Bake::CandidateStatus;
			return Name == "clmbl#0" && &Lower == &SourceNodes[2] && &Upper == &SourceNodes[1] ? Ready : Incompatible; });
	if (!Expect(Authored.has_value(), "The source annotations must validate against the original node order."))
	{
		return false;
	}
	auto Source = *Authored;
	const auto Remapped = Annotations::RemapNodes(Source, *Written);
	if (!Expect(Remapped && Remapped->Links.size() == 2 && Remapped->Areas.size() == 3, "The remap retains both directions and all tactical areas."))
	{
		return false;
	}
	const auto& Up = Remapped->Links[0];
	const auto& Down = Remapped->Links[1];
	bool Passed = Expect(
		Up.Name == "clmbl#0" && Up.Travel == Annotations::Direction::Up && Up.Cost == 4.5f && Up.Entry == 1 && Up.Exit == 0 &&
			Down.Travel == Annotations::Direction::Down && Down.Entry == 0 && Down.Exit == 1 && Source.Links[0].Entry == 2,
		"The traversal endpoints follow the permutation while metadata and source records are preserved."
	);
	Passed &= Expect(
		Remapped->Areas[0].Nodes == std::vector<u32>{1, 0} && Remapped->Areas[0].Extent.Maximum.Y == 2 &&
			Remapped->Areas[1].Nodes == std::vector<u32>{3} && Remapped->Areas[2].Nodes.empty(),
		"Every tactical anchor follows the permutation and keeps its area extent."
	);
	Passed &= Expect(Remapped->GridGuid == Options.OutputGuid && Remapped->GridHash == Navigation::Sha256(Written->GetBytes()), "The remapped records carry the new GUID and exact candidate hash.");
	const auto StaleIdentity = Annotations::RemapNodes(*Remapped, *Written);
	Passed &= Expect(!StaleIdentity && StaleIdentity.error().Code == Annotations::Error::WrongGrid, "Remapping a sidecar twice must reject the stale source identity.");
	Source.GridHash[0] = 'b';
	const auto WrongHash = Annotations::RemapNodes(Source, *Written);
	Passed &= Expect(!WrongHash && WrongHash.error().Code == Annotations::Error::WrongGrid, "A matching source GUID cannot authorize a different source grid hash.");
	Source.GridHash = SourceHash;
	Source.Links[1].Exit = 4;
	const auto WrongEndpoint = Annotations::RemapNodes(Source, *Written);
	Passed &= Expect(!WrongEndpoint && WrongEndpoint.error().Code == Annotations::Error::InvalidEndpoint && WrongEndpoint.error().Node == 4 && Source.Links[0].Entry == 2, "A stale traversal endpoint rejects the entire remap.");
	Source.Links[1].Exit = 2;
	Source.Areas[1].Nodes.push_back(NoNode);
	const auto WrongAnchor = Annotations::RemapNodes(Source, *Written);
	Passed &= Expect(!WrongAnchor && WrongAnchor.error().Code == Annotations::Error::InvalidAreaNode && WrongAnchor.error().Node == NoNode && Source.Areas[0].Nodes[0] == 2, "A missing tactical anchor rejects the entire remap.");
	return Passed;
}

static bool CheckFlatFractionalGrid()
{
	constexpr BakedNode Flat[]{
		{{7.62f, -3.f, -15.1f}, 126, 0, 0, {1, NoNode, NoNode, NoNode}},
		{{7.25f, -3.f, -15.5f}, 126, 0, 0},
	};
	const auto Written = SerializedGrid::Write(Flat, {11, .25f, {}, {1, 0}});
	if (!Expect(Written.has_value(), "A fresh flat grid needs no source identity and has a positive native Y scale."))
	{
		return false;
	}
	const auto Reloaded = Grid::Read(Written->GetBytes());
	return Expect(Reloaded && Reloaded->GetNodes().size() == 2 && Reloaded->GetNodes()[1].Position.X == 7.50f && Reloaded->GetNodes()[1].Position.Y == -3.f && Reloaded->GetNodes()[1].Position.Z == -15.f && Reloaded->GetNodes()[1].PackedCell == 5 && Reloaded->GetNodes()[1].Links[0] == 0, "Native axes round independently to the nearest cell and a flat layer keeps its exact Y.");
}

bool Run()
{
	bool Passed = CheckFormats();
	Passed &= CheckInvalidInputs();
	Passed &= CheckFlatFractionalGrid();
	Passed &= CheckDependentNodes();
	if (Passed)
	{
		std::puts("Arena native grid writer checks passed");
	}
	return Passed;
}
} // namespace ArenaNativeGridWriterTests

