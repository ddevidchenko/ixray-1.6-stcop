#include "CoopWorkerMapGameplay.h"
#include "WireEndian.h"

#include <algorithm>

namespace Multiplayer::Coop::Ipc
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr xr_array<u8, 4> MapSignature{'C', 'M', 'B', 1};
constexpr u8 MapRequestKind = 1;
constexpr u8 MapReplyKind = 2;
constexpr std::size_t MapActorSize = 26;
constexpr std::size_t PortalCountOffset = 42;

static_assert(MapGameplayInputSize == MapActorSize + sizeof(u32) + Detail::GameplayInputSize);
static_assert(MapActorSampleSize == MapActorSize + sizeof(u8) + ActorSnapshotSize);
static_assert(MaxMapGameplayInputBytes <= MaxMapGameplayReplyBytes && MaxMapGameplayReplyBytes <= MaxSnapshotPayload);
static_assert(MaxWorkerSurvivors <= 16);

bool ValidKey(MapGameplayKey Key) noexcept
{
	return Key.World.ServerSession && Key.World.WorldEpoch && Key.Worker.Incarnation && Key.RequestId;
}

Frame EncodeKey(MapGameplayKey Key, u8 Kind, u8 Count) noexcept
{
	Frame Bytes{MapSignature[0], MapSignature[1], MapSignature[2], MapSignature[3], Kind, 0, 0, Count};
	const auto Fields = xr_span(Bytes);
	WriteLittleEndian(Fields.subspan<8, 8>(), Key.World.ServerSession);
	WriteLittleEndian(Fields.subspan<16, 4>(), Key.World.WorldEpoch);
	WriteLittleEndian(Fields.subspan<20, 4>(), Key.Worker.Map);
	WriteLittleEndian(Fields.subspan<24, 8>(), Key.Worker.Incarnation);
	WriteLittleEndian(Fields.subspan<32, 4>(), Key.RequestId);
	return Bytes;
}

bool Zero(xr_span<const u8> Bytes) noexcept
{
	return std::ranges::all_of(Bytes, [](u8 Byte) { return Byte == 0; });
}

std::optional<MapGameplayKey> DecodeKey(const Frame& Packet, u8 Kind) noexcept
{
	const auto Bytes = xr_span(Packet);
	if (!std::ranges::equal(Bytes.first<4>(), MapSignature) || Bytes[4] != Kind || Bytes[5] ||
		Bytes[7] > MaxWorkerSurvivors || (Kind == MapRequestKind && Bytes[PortalCountOffset]) || !Zero(Bytes.subspan<PortalCountOffset + 1>()))
	{
		return {};
	}
	const MapGameplayKey Key{
		{ReadLittleEndian<u64>(Bytes.subspan<8, 8>()), ReadLittleEndian<u32>(Bytes.subspan<16, 4>())},
		{ReadLittleEndian<u32>(Bytes.subspan<20, 4>()), ReadLittleEndian<u64>(Bytes.subspan<24, 8>())},
		ReadLittleEndian<u32>(Bytes.subspan<32, 4>())
	};
	return ValidKey(Key) ? std::optional(Key) : std::nullopt;
}

bool ValidActor(const MapActor& Actor) noexcept
{
	return Actor.Profile && Actor.LeaseGeneration && Actor.Body.IsAssigned();
}

void WriteActor(const MapActor& Actor, xr_span<u8, MapActorSize> Fields) noexcept
{
	WriteLittleEndian(Fields.subspan<0, 8>(), Actor.Profile);
	WriteLittleEndian(Fields.subspan<8, 8>(), Actor.LeaseGeneration);
	WriteLittleEndian(Fields.subspan<16, 2>(), Actor.Body.ObjectId);
	WriteLittleEndian(Fields.subspan<18, 4>(), Actor.Body.Generation);
	WriteLittleEndian(Fields.subspan<22, 4>(), Actor.Body.LifeId);
}

MapActor ReadActor(xr_span<const u8, MapActorSize> Fields) noexcept
{
	return {ReadLittleEndian<u64>(Fields.subspan<0, 8>()), ReadLittleEndian<u64>(Fields.subspan<8, 8>()),
		{ReadLittleEndian<u16>(Fields.subspan<16, 2>()), ReadLittleEndian<u32>(Fields.subspan<18, 4>()),
			ReadLittleEndian<u32>(Fields.subspan<22, 4>())}};
}

bool SameLife(const MapActor& First, const MapActor& Second) noexcept
{
	return First.Profile == Second.Profile && First.Body.LifeId == Second.Body.LifeId;
}

bool ValidInput(const MapGameplayInput& Input, xr_span<const MapGameplayInput> Previous) noexcept
{
	return ValidActor(Input.Actor) && Input.ConnectionEpoch && Input.Command.IsValid() &&
		std::ranges::none_of(Previous, [&](const MapGameplayInput& Prior) { return SameLife(Prior.Actor, Input.Actor); });
}

bool ValidSample(const MapActor& Actor, xr_span<const MapActorSample> Previous) noexcept
{
	return ValidActor(Actor) && std::ranges::none_of(Previous, [&](const MapActorSample& Prior) {
		return SameLife(Prior.Actor, Actor) || Prior.Actor.Body.ObjectId == Actor.Body.ObjectId;
	});
}
}

std::optional<MapGameplayPacket> EncodeMapGameplayRequest(MapGameplayKey Key, xr_span<const MapGameplayInput> Inputs) noexcept
{
	if (!ValidKey(Key) || Inputs.size() > MaxWorkerSurvivors)
	{
		return {};
	}
	MapGameplayPacket Packet{EncodeKey(Key, MapRequestKind, static_cast<u8>(Inputs.size()))};
	auto Bytes = xr_span<u8>(Packet.Bytes);
	for (std::size_t Index = 0; Index < Inputs.size(); ++Index)
	{
		const auto& Input = Inputs[Index];
		if (!ValidInput(Input, Inputs.first(Index)))
		{
			return {};
		}
		const auto Record = Bytes.first<MapGameplayInputSize>();
		WriteActor(Input.Actor, Record.first<MapActorSize>());
		WriteLittleEndian(Record.subspan<MapActorSize, sizeof(u32)>(), Input.ConnectionEpoch);
		Detail::WriteGameplayInput(Input.Command, Record.last<Detail::GameplayInputSize>());
		Bytes = Bytes.subspan(MapGameplayInputSize);
	}
	Packet.Size = static_cast<u16>(Inputs.size() * MapGameplayInputSize);
	return Packet;
}

std::optional<MapGameplayRequest> DecodeMapGameplayRequest(const Frame& Packet) noexcept
{
	const auto Key = DecodeKey(Packet, MapRequestKind);
	if (!Key || Packet[6] || !Zero(xr_span(Packet).subspan<36, 6>()))
	{
		return {};
	}
	return MapGameplayRequest{*Key, Packet[7]};
}

std::optional<xr_array<MapGameplayInput, MaxWorkerSurvivors>> DecodeMapGameplayInputs(
	const MapGameplayRequest& Request, xr_span<const u8> Payload) noexcept
{
	if (Request.InputCount > MaxWorkerSurvivors || Payload.size() != Request.InputCount * MapGameplayInputSize)
	{
		return {};
	}
	xr_array<MapGameplayInput, MaxWorkerSurvivors> Inputs{};
	for (std::size_t Index = 0; Index < Request.InputCount; ++Index)
	{
		const auto Record = Payload.first<MapGameplayInputSize>();
		const auto Command = Detail::ReadGameplayInput(Record.last<Detail::GameplayInputSize>());
		if (!Command)
		{
			return {};
		}
		auto& Input = Inputs[Index];
		Input = {ReadActor(Record.first<MapActorSize>()), ReadLittleEndian<u32>(Record.subspan<MapActorSize, sizeof(u32)>()), *Command};
		if (!ValidInput(Input, xr_span(Inputs).first(Index)))
		{
			return {};
		}
		Payload = Payload.subspan(MapGameplayInputSize);
	}
	return Inputs;
}

std::optional<MapGameplayPacket> EncodeMapGameplayReply(const MapGameplayReply& Reply) noexcept
{
	if (!ValidKey(Reply.Key) || (Reply.Capture && Reply.Capture->Count > MaxWorkerSurvivors))
	{
		return {};
	}
	MapGameplayPacket Packet{EncodeKey(Reply.Key, MapReplyKind, Reply.Capture ? Reply.Capture->Count : 0)};
	if (!Reply.Capture)
	{
		return Packet;
	}
	const auto& Capture = *Reply.Capture;
	Packet.Header[6] = 1;
	auto Header = xr_span(Packet.Header);
	WriteLittleEndian(Header.subspan<36, 4>(), Capture.Tick);
	WriteLittleEndian(Header.subspan<40, 2>(), Capture.StagedInputs);

	const auto Roster = Capture.Actors();
	auto Bytes = xr_span<u8>(Packet.Bytes);
	for (std::size_t Index = 0; Index < Roster.size(); ++Index)
	{
		const auto& Sample = Roster[Index];
		if (Sample.State.Tick != Capture.Tick || !ValidSample(Sample.Actor, Roster.first(Index)) ||
			(Sample.Portal && (!Sample.State.Alive || Sample.Portal->View().empty())))
		{
			return {};
		}
		const auto Record = Bytes.first<MapActorSampleSize>();
		WriteActor(Sample.Actor, Record.first<MapActorSize>());
		Record[MapActorSize] = Detail::ActorSnapshotFlags(Sample.State);
		const auto State = EncodeActorSnapshot(Sample.State);
		std::ranges::copy(State, Record.last<ActorSnapshotSize>().begin());
		Bytes = Bytes.subspan(MapActorSampleSize);
	}
	// Each portal record follows the poses with a roster index and a zero-padded name.
	for (u8 Index = 0; Index < Capture.Count; ++Index)
	{
		if (const auto& Portal = Roster[Index].Portal)
		{
			Bytes[0] = Index;
			std::ranges::copy(Portal->View(), Bytes.begin() + 1);
			Bytes = Bytes.subspan(MapPortalSampleSize);
			++Packet.Header[PortalCountOffset];
		}
	}
	Packet.Size = static_cast<u16>(Packet.Bytes.size() - Bytes.size());
	return Packet;
}

std::optional<u16> MapGameplayReplySize(const Frame& Packet, const MapGameplayRequest& Request) noexcept
{
	if (Request.InputCount > MaxWorkerSurvivors || DecodeKey(Packet, MapReplyKind) != Request.Key || Packet[6] > 1)
	{
		return {};
	}
	const auto Header = xr_span(Packet);
	if (!Packet[6])
	{
		return !Packet[7] && Zero(Header.subspan<36, 7>()) ? std::optional<u16>(0) : std::nullopt;
	}
	if (Packet[PortalCountOffset] > Packet[7] || (static_cast<u32>(ReadLittleEndian<u16>(Header.subspan<40, 2>())) >> Request.InputCount))
	{
		return {};
	}
	return static_cast<u16>(Packet[7] * MapActorSampleSize + Packet[PortalCountOffset] * MapPortalSampleSize);
}

std::optional<MapGameplayReply> DecodeMapGameplayReply(const Frame& Packet, const MapGameplayRequest& Request,
	xr_span<const u8> Payload) noexcept
{
	const auto Size = MapGameplayReplySize(Packet, Request);
	if (!Size || Payload.size() != *Size)
	{
		return {};
	}
	MapGameplayReply Reply{Request.Key};
	if (!Packet[6])
	{
		return Reply;
	}
	const auto Header = xr_span(Packet);
	auto& Capture = Reply.Capture.emplace();
	Capture.Tick = ReadLittleEndian<u32>(Header.subspan<36, 4>());
	Capture.StagedInputs = ReadLittleEndian<u16>(Header.subspan<40, 2>());
	Capture.Count = Packet[7];
	for (std::size_t Index = 0; Index < Capture.Count; ++Index)
	{
		const auto Record = Payload.first<MapActorSampleSize>();
		const auto Actor = ReadActor(Record.first<MapActorSize>());
		const auto State = Detail::ReadActorSnapshot(Capture.Tick, Record[MapActorSize], Record.last<ActorSnapshotSize>());
		if (!State || !ValidSample(Actor, xr_span(Capture.Roster).first(Index)))
		{
			return {};
		}
		Capture.Roster[Index] = {Actor, *State};
		Payload = Payload.subspan(MapActorSampleSize);
	}
	for (u8 Index = 0; Index < Packet[PortalCountOffset]; ++Index)
	{
		const u8 Actor = Payload[0];
		const auto Name = Payload.subspan<1, PortalName::Capacity>();
		const auto End = std::ranges::find(Name, u8(0));
		const auto Portal = PortalName::Parse({reinterpret_cast<const char*>(Name.data()), static_cast<std::size_t>(End - Name.begin())});
		if (Actor >= Capture.Count || !Capture.Roster[Actor].State.Alive || Capture.Roster[Actor].Portal ||
			!Portal || !Zero(Name.subspan(static_cast<std::size_t>(End - Name.begin()))))
		{
			return {};
		}
		Capture.Roster[Actor].Portal = Portal;
		Payload = Payload.subspan(MapPortalSampleSize);
	}
	return Reply;
}
}
