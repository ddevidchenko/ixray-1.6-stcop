#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "../../xrNetServer/Multiplayer/WireEndian.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <optional>

namespace Multiplayer::WorkerPatrolFile
{
inline constexpr u32 RegistryChunk = 0x1000;
inline constexpr u32 VersionChunk = 1;
inline constexpr u32 PointsChunk = 2;
inline constexpr u32 LinksChunk = 3;
inline constexpr u32 NameChunk = 5;
inline constexpr u16 Version = 0x0013;

enum class Status { Absent, Ready, Invalid, Compressed };

namespace Detail
{
inline constexpr u32 CompressionMark = 0x80000000u;
using Bytes = xr_span<const u8>;

struct Chunk
{
	u32 Id;
	Bytes Data;
};

class Reader
{
public:
	explicit Reader(Bytes Data) : Unread(Data) {}
	[[nodiscard]] bool Empty() const { return Unread.empty(); }

	template <class Value>
	[[nodiscard]] std::optional<Value> Read()
	{
		if (Unread.size() < sizeof(Value))
		{
			return std::nullopt;
		}
		const auto Result = Wire::Detail::ReadLittleEndian<Value>(Unread.first<sizeof(Value)>());
		Unread = Unread.subspan<sizeof(Value)>();
		return Result;
	}

	[[nodiscard]] std::optional<Chunk> ReadChunk()
	{
		const auto Id = Read<u32>();
		const auto Size = Read<u32>();
		if (!Id || !Size || *Size > Unread.size())
		{
			return std::nullopt;
		}
		const Chunk Result{*Id, Unread.first(*Size)};
		Unread = Unread.subspan(*Size);
		return Result;
	}

	[[nodiscard]] std::optional<xr_string_view> ReadName()
	{
		const auto End = std::ranges::find(Unread, u8{0});
		if (End == Unread.end())
		{
			return std::nullopt;
		}
		const auto Length = static_cast<std::size_t>(End - Unread.begin());
		const xr_string_view Name(reinterpret_cast<const char*>(Unread.data()), Length);
		Unread = Unread.subspan(Length + 1);
		return Name;
	}

	[[nodiscard]] std::optional<f32> ReadFloat()
	{
		const auto Bits = Read<u32>();
		if (Bits && std::isfinite(std::bit_cast<f32>(*Bits)))
		{
			return std::bit_cast<f32>(*Bits);
		}
		return std::nullopt;
	}

private:
	Bytes Unread;
};

inline std::optional<u16> ReadPoints(Bytes Data)
{
	Reader Points(Data);
	const auto Count = Points.Read<u16>();
	if (!Count)
	{
		return std::nullopt;
	}
	for (u32 Index = 0; Index < *Count; ++Index)
	{
		if (!Points.ReadFloat() || !Points.ReadFloat() || !Points.ReadFloat() ||
			!Points.Read<u32>() || !Points.ReadName())
		{
			return std::nullopt;
		}
	}
	return Points.Empty() ? Count : std::nullopt;
}

template <class EdgeSet>
bool ValidLinks(Bytes Data, u16 PointCount)
{
	Reader Links(Data);
	const auto Count = Links.Read<u16>();
	if (!Count)
	{
		return false;
	}
	EdgeSet Seen;
	for (u32 Index = 0; Index < *Count; ++Index)
	{
		const auto From = Links.Read<u16>();
		const auto To = Links.Read<u16>();
		const auto Weight = Links.ReadFloat();
		if (!From || !To || *From >= PointCount || *To >= PointCount || !Weight || *Weight < 0.f ||
			!Seen.insert((u32{*From} << 16) | *To).second)
		{
			return false;
		}
	}
	return Links.Empty();
}

template <class EdgeSet>
std::optional<xr_string_view> ReadPath(Bytes Data)
{
	Reader Chunks(Data);
	xr_array<std::optional<Bytes>, NameChunk + 1> Parts{};
	while (!Chunks.Empty())
	{
		const auto Part = Chunks.ReadChunk();
		if (!Part)
		{
			return std::nullopt;
		}
		const auto Id = Part->Id & ~CompressionMark;
		if (Id != VersionChunk && Id != NameChunk && Id != PointsChunk && Id != LinksChunk)
		{
			continue;
		}
		if (Part->Id != Id || Parts[Id])
		{
			return std::nullopt;
		}
		Parts[Id] = Part->Data;
	}
	if (!Parts[VersionChunk] || !Parts[NameChunk] || !Parts[PointsChunk] || !Parts[LinksChunk])
	{
		return std::nullopt;
	}
	Reader PathVersion(*Parts[VersionChunk]);
	Reader PathName(*Parts[NameChunk]);
	const auto Name = PathName.ReadName();
	if (PathVersion.Read<u16>() != Version || !PathVersion.Empty() || !Name || Name->empty() || !PathName.Empty())
	{
		return std::nullopt;
	}
	const auto Points = ReadPoints(*Parts[PointsChunk]);
	return Points && ValidLinks<EdgeSet>(*Parts[LinksChunk], *Points) ? Name : std::nullopt;
}
}

// Validate the complete raw registry before the native loader can publish any paths.
template <class NameSet, class EdgeSet>
[[nodiscard]] Status Validate(xr_span<const u8> Data)
{
	Detail::Reader Chunks(Data);
	std::optional<Detail::Bytes> Registry;
	while (!Chunks.Empty())
	{
		const auto Chunk = Chunks.ReadChunk();
		if (!Chunk)
		{
			return Status::Invalid;
		}
		if ((Chunk->Id & ~Detail::CompressionMark) == RegistryChunk)
		{
			if (Registry)
			{
				return Status::Invalid;
			}
			if (Chunk->Id != RegistryChunk)
			{
				return Status::Compressed;
			}
			Registry = Chunk->Data;
		}
	}
	if (!Registry)
	{
		return Status::Absent;
	}

	Detail::Reader Paths(*Registry);
	NameSet Names;
	while (!Paths.Empty())
	{
		const auto Path = Paths.ReadChunk();
		if (!Path)
		{
			return Status::Invalid;
		}
		if (Path->Id & Detail::CompressionMark)
		{
			return Status::Compressed;
		}
		const auto Name = Detail::ReadPath<EdgeSet>(Path->Data);
		if (!Name || !Names.insert(*Name).second)
		{
			return Status::Invalid;
		}
	}
	return Status::Ready;
}
}
