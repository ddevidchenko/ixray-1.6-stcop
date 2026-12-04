#include "GameMaterialReader.h"

#include <algorithm>
#include <bit>

namespace Multiplayer::ArenaCollision
{
namespace
{
constexpr u32 LibraryVersion = 0x1000;
constexpr u32 LibraryMaterials = 0x1002;
constexpr u32 MaterialMain = 0x1000;
constexpr u32 MaterialFlags = 0x1001;
constexpr u32 MaterialFactors = 0x1003;
constexpr u32 CompressionBit = 1u << 31;
constexpr u32 PassableFlag = 1u << 7;
constexpr u32 DynamicFlag = 1u << 8;
constexpr u32 ActorObstacleFlag = 1u << 12;

u32 ReadInteger(Bytes Data)
{
	u32 Value = 0;
	for (std::size_t Index = 0; Index < Data.size(); ++Index)
	{
		Value |= u32(Data[Index]) << (8 * Index);
	}
	return Value;
}

struct Chunk
{
	u32 Id;
	Bytes Payload;

	bool Compressed() const { return (Id & CompressionBit) != 0; }
};

std::expected<Chunk, MaterialError> TakeChunk(Bytes& Data)
{
	if (Data.size() < 8)
	{
		return std::unexpected(MaterialError::InvalidChunks);
	}
	const u32 Id = ReadInteger(Data.first(4));
	const u32 Size = ReadInteger(Data.subspan(4, 4));
	Data = Data.subspan(8);
	if (Size > Data.size())
	{
		return std::unexpected(MaterialError::InvalidChunks);
	}
	const auto Payload = Data.first(Size);
	Data = Data.subspan(Size);
	return Chunk{Id, Payload};
}

template <std::size_t Count>
std::expected<xr_array<Bytes, Count>, MaterialError> ReadFields(Bytes Data, const xr_array<u32, Count>& Ids)
{
	xr_array<Bytes, Count> Fields{};
	xr_array<bool, Count> Seen{};
	while (!Data.empty())
	{
		const auto Field = TakeChunk(Data);
		if (!Field)
		{
			return std::unexpected(Field.error());
		}
		const auto Match = std::ranges::find(Ids, Field->Id & ~CompressionBit);
		if (Match == Ids.end())
		{
			continue;
		}
		if (Field->Compressed())
		{
			return std::unexpected(MaterialError::UnsupportedCompression);
		}
		const auto Index = std::size_t(Match - Ids.begin());
		if (Seen[Index])
		{
			return std::unexpected(MaterialError::InvalidChunks);
		}
		Seen[Index] = true;
		Fields[Index] = Field->Payload;
	}
	if (!std::ranges::all_of(Seen, [](bool Present)
							 { return Present; }))
	{
		return std::unexpected(MaterialError::InvalidChunks);
	}
	return Fields;
}
} // namespace

std::expected<MaterialTable, MaterialError> ReadGameMaterials(Bytes Data)
{
	const auto Header = ReadFields(Data, xr_array{LibraryVersion, LibraryMaterials});
	if (!Header)
	{
		return std::unexpected(Header.error());
	}
	auto [Version, Entries] = *Header;
	if (Version.size() != 2 || ReadInteger(Version) != 1)
	{
		return std::unexpected(MaterialError::UnsupportedVersion);
	}

	MaterialTable Result;
	while (!Entries.empty())
	{
		const auto Entry = TakeChunk(Entries);
		if (!Entry)
		{
			return std::unexpected(Entry.error());
		}
		if (Entry->Compressed())
		{
			return std::unexpected(MaterialError::UnsupportedCompression);
		}
		const auto Fields = ReadFields(Entry->Payload, xr_array{MaterialMain, MaterialFlags, MaterialFactors});
		if (!Fields)
		{
			return std::unexpected(Fields.error());
		}
		const auto [Main, Flags, Factors] = *Fields;
		if (Main.size() < 6 || Main[4] == 0 || std::ranges::find(Main.subspan(4), u8(0)) == Main.end() ||
			Flags.size() != 4 || Factors.size() != 16)
		{
			return std::unexpected(MaterialError::InvalidRecord);
		}
		// Native factors are shoot, bounce damage, visual transparency and sound.
		const f32 Visibility = std::bit_cast<f32>(ReadInteger(Factors.subspan(8, 4)));
		if (!(Visibility >= 0.f && Visibility <= 1.f))
		{
			return std::unexpected(MaterialError::InvalidRecord);
		}
		const u32 Id = ReadInteger(Main.first(4));
		const u32 Bits = ReadInteger(Flags);
		if (!Result.emplace(Id, Material{Visibility, (Bits & DynamicFlag) != 0, (Bits & PassableFlag) != 0, (Bits & ActorObstacleFlag) != 0}).second)
		{
			return std::unexpected(MaterialError::DuplicateId);
		}
	}
	return Result;
}

const char* Describe(MaterialError Code)
{
	using enum MaterialError;
	switch (Code)
	{
		case InvalidChunks:
			return "invalid material chunks or missing required fields";
		case UnsupportedVersion:
			return "unsupported game material library version";
		case UnsupportedCompression:
			return "compressed material chunks are unsupported";
		case InvalidRecord:
			return "invalid material record or visual transparency";
		case DuplicateId:
			return "duplicate game material ID";
	}
	return "unknown game material error";
}
} // namespace Multiplayer::ArenaCollision

