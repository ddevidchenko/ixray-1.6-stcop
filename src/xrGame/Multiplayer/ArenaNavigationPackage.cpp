#ifdef XRGAME_EXPORTS
#include "StdAfx.h"
#endif
#include "ArenaNavigationPackage.h"
#include "StalkerNavigation.h"

#include <bit>

#include <openssl/sha.h>

namespace Multiplayer::ArenaNavigation
{
Digest Sha256(Bytes Data)
{
	xr_array<unsigned char, SHA256_DIGEST_LENGTH> Raw{};
	SHA256_CTX Context;
	SHA256_Init(&Context);
	SHA256_Update(&Context, Data.data(), Data.size());
	SHA256_Final(Raw.data(), &Context);
	constexpr char Hex[] = "0123456789abcdef";
	Digest Hash{};
	for (std::size_t Index = 0; Index < Raw.size(); ++Index)
	{
		Hash[Index * 2] = Hex[Raw[Index] >> 4];
		Hash[Index * 2 + 1] = Hex[Raw[Index] & 0xf];
	}
	return Hash;
}

namespace
{
constexpr xr_array<u8, 4> StanceMagic{'A', 'N', 'S', 'T'};
constexpr u32 StanceLegacyVersion = 1;
constexpr u32 StanceProfileVersion = 2;
constexpr std::size_t StanceHeaderSize = 28;
constexpr std::size_t StanceProfileSize = 4 * sizeof(u32);
constexpr std::size_t StanceLinkCount = StanceNode{}.Links.size();
constexpr std::size_t StanceRecordSize = 1 + StanceLinkCount * sizeof(u32);

template <class Integer>
Integer ReadLittleEndian(Bytes Data, std::size_t Offset)
{
	Integer Value = 0;
	for (std::size_t Index = 0; Index < sizeof(Integer); ++Index)
	{
		Value |= Integer(Data[Offset + Index]) << (Index * 8);
	}
	return Value;
}

template <class Integer>
void AppendLittleEndian(std::vector<u8>& Data, Integer Value)
{
	for (std::size_t Index = 0; Index < sizeof(Integer); ++Index)
	{
		Data.push_back(u8(Value >> (Index * 8)));
	}
}

Stance PoseAt(Bytes Records, u32 Node)
{
	return static_cast<Stance>(Records[StanceRecordSize * Node]);
}

u32 CrouchLinkAt(Bytes Records, u32 Node, std::size_t Slot)
{
	return ReadLittleEndian<u32>(Records, StanceRecordSize * Node + 1 + Slot * sizeof(u32));
}
}

bool ValidStanceProfile(const StanceProfile& Profile)
{
	const auto Valid = [](const StanceClearance& Clearance)
	{
		return std::isfinite(Clearance.HalfWidth) && Clearance.HalfWidth > 0.f &&
			std::isfinite(Clearance.Height) && Clearance.Height > 0.f;
	};
	const auto& [Standing, Crouching] = Profile;
	return Valid(Standing) && Valid(Crouching) && Crouching.HalfWidth <= Standing.HalfWidth && Crouching.Height <= Standing.Height;
}

std::vector<u8> SerializeStances(xr_array<u64, 2> Guid, xr_span<const StanceNode> Nodes, std::optional<StanceProfile> Profile)
{
	std::vector<u8> Data;
	Data.reserve(StanceHeaderSize + (Profile ? StanceProfileSize : 0) + StanceRecordSize * Nodes.size());
	Data.insert(Data.end(), StanceMagic.begin(), StanceMagic.end());
	AppendLittleEndian(Data, Profile ? StanceProfileVersion : StanceLegacyVersion);
	AppendLittleEndian(Data, Guid[0]);
	AppendLittleEndian(Data, Guid[1]);
	AppendLittleEndian(Data, u32(Nodes.size()));
	if (Profile)
	{
		for (const auto& Clearance : {Profile->Standing, Profile->Crouching})
		{
			AppendLittleEndian(Data, std::bit_cast<u32>(Clearance.HalfWidth));
			AppendLittleEndian(Data, std::bit_cast<u32>(Clearance.Height));
		}
	}
	for (const auto& Node : Nodes)
	{
		Data.push_back(static_cast<u8>(Node.Pose));
		for (u32 Link : Node.Links)
		{
			AppendLittleEndian(Data, Link);
		}
	}
	return Data;
}

bool StanceTable::SizeFits(std::size_t Size, u32 Nodes)
{
	const u64 LegacySize = StanceHeaderSize + u64(StanceRecordSize) * Nodes;
	return Nodes != 0 && (Size == LegacySize || Size == LegacySize + StanceProfileSize);
}

std::optional<StanceTable> StanceTable::Read(Bytes Data, const GridIdentity& Grid)
{
	if (!SizeFits(Data.size(), Grid.Nodes) ||
		!std::ranges::equal(Data.first(StanceMagic.size()), StanceMagic) ||
		ReadLittleEndian<u64>(Data, 8) != Grid.Guid[0] || ReadLittleEndian<u64>(Data, 16) != Grid.Guid[1] ||
		ReadLittleEndian<u32>(Data, 24) != Grid.Nodes)
	{
		return {};
	}
	const u32 Version = ReadLittleEndian<u32>(Data, 4);
	const bool HasProfile = Version == StanceProfileVersion;
	const std::size_t HeaderBytes = StanceHeaderSize + (HasProfile ? StanceProfileSize : 0);
	if ((!HasProfile && Version != StanceLegacyVersion) || Data.size() != HeaderBytes + u64(StanceRecordSize) * Grid.Nodes)
	{
		return {};
	}
	std::optional<StanceProfile> Profile;
	if (HasProfile)
	{
		const auto ReadExtent = [&](std::size_t Index)
		{
			return std::bit_cast<f32>(ReadLittleEndian<u32>(Data, StanceHeaderSize + Index * sizeof(u32)));
		};
		Profile = StanceProfile{{ReadExtent(0), ReadExtent(1)}, {ReadExtent(2), ReadExtent(3)}};
		if (!ValidStanceProfile(*Profile))
		{
			return {};
		}
	}
	const Bytes Records = Data.subspan(HeaderBytes);
	for (u32 Node = 0; Node < Grid.Nodes; ++Node)
	{
		const auto Pose = PoseAt(Records, Node);
		if (Pose != Stance::Standing && Pose != Stance::Crouching && Pose != Stance::Both)
		{
			return {};
		}
		for (std::size_t Slot = 0; Slot < StanceLinkCount; ++Slot)
		{
			const u32 Target = CrouchLinkAt(Records, Node, Slot);
			if (Target != NoCrouchLink &&
				(Pose == Stance::Standing || Target >= Grid.Nodes || Target == Node || PoseAt(Records, Target) == Stance::Standing))
			{
				return {};
			}
		}
	}
	return StanceTable(Records, Profile);
}

bool StanceTable::AllowsStanding(u32 Node) const
{
	return Node < Records.size() / StanceRecordSize && PoseAt(Records, Node) != Stance::Crouching;
}

bool StanceTable::AllowsCrouching(u32 Node) const
{
	return Node < Records.size() / StanceRecordSize && PoseAt(Records, Node) != Stance::Standing;
}

u32 StanceTable::CrouchLink(u32 Node, u8 Slot) const
{
	if (Node >= Records.size() / StanceRecordSize || Slot >= StanceLinkCount)
	{
		return NoCrouchLink;
	}
	return CrouchLinkAt(Records, Node, Slot);
}

std::optional<u32> ReadCollisionParts(Bytes Data)
{
	if (Data.size() < CollisionHeaderSize)
	{
		return {};
	}
	const u32 Version = ReadLittleEndian<u32>(Data, 0);
	if (Version == 4)
	{
		return 0;
	}
	if (Version != 5 || Data.size() != CollisionHeaderSize + sizeof(u32))
	{
		return {};
	}
	const u32 Count = ReadLittleEndian<u32>(Data, CollisionHeaderSize);
	if (Count == 0 || Count > MaxCollisionParts)
	{
		return {};
	}
	return Count;
}

bool GridExtentsFit(f32 WidthInCells, f32 DepthInCells) noexcept
{
	return std::isfinite(WidthInCells) && std::isfinite(DepthInCells) &&
		(f64{WidthInCells} + 2.0) * (f64{DepthInCells} + 2.0) < (1u << 24);
}

std::optional<GridIdentity> ReadGridIdentity(Bytes Data)
{
	if (Data.size() < GridHeaderSize)
	{
		return {};
	}
	const u32 NodeSize = GetGridNodeLayout(ReadLittleEndian<u32>(Data, 0)).Size;
	const u32 Count = ReadLittleEndian<u32>(Data, 4);
	const auto ReadFloat = [&](std::size_t Offset) { return std::bit_cast<f32>(ReadLittleEndian<u32>(Data, Offset)); };
	const f32 CellSize = ReadFloat(8);
	if (!StalkerNavigation::ArenaGridFits(Data.size(), GridHeaderSize, Count, NodeSize, CellSize, ReadFloat(12)))
	{
		return {};
	}
	for (std::size_t Axis = 0; Axis < 3; ++Axis)
	{
		const f32 Minimum = ReadFloat(16 + Axis * sizeof(f32));
		const f32 Maximum = ReadFloat(28 + Axis * sizeof(f32));
		if (!std::isfinite(Minimum) || !std::isfinite(Maximum) || Maximum < Minimum)
		{
			return {};
		}
	}
	// The native constructor performs the extent subtraction in single precision.
	const f32 Rows = (ReadFloat(36) - ReadFloat(24)) / CellSize;
	const f32 Columns = (ReadFloat(28) - ReadFloat(16)) / CellSize;
	if (!GridExtentsFit(Columns, Rows))
	{
		return {};
	}
	return GridIdentity{{ReadLittleEndian<u64>(Data, 40), ReadLittleEndian<u64>(Data, 48)}, Count};
}

const char* Describe(Status Code)
{
	switch (Code)
	{
	case Status::Ready: return "ready";
	case Status::MissingPackage: return "navigation package missing";
	case Status::InvalidSize: return "navigation package size invalid";
	case Status::InvalidVersion: return "unsupported navigation package version";
	case Status::WrongMap: return "map name mismatch";
	case Status::WrongVersion: return "map version mismatch";
	case Status::WrongAgent: return "agent profile mismatch";
	case Status::InvalidPartCount: return "collision part count mismatch or invalid";
	case Status::InvalidManifest: return "invalid navigation manifest";
	case Status::MissingAsset: return "required navigation input missing";
	case Status::UnreadableAsset: return "navigation input unreadable or empty";
	case Status::StaleAsset: return "navigation input SHA-256 mismatch";
	case Status::InvalidPayload: return "traversal size or SHA-256 mismatch";
	case Status::InvalidLinks: return "invalid traversal records or level.ai GUID mismatch";
	case Status::UnsupportedStance: return "stance-aware navigation is required for this package";
	case Status::InvalidStance: return "invalid crouch stance records or level.ai identity mismatch";
	case Status::InvalidStanceLanding: return "ladder endpoint requires crouching";
	}
	return "unknown navigation validation status";
}
}
