#pragma once

#include "CoopWorkerGameplay.h"
#include "CoopPortalEntry.h"

namespace Multiplayer::Coop::Ipc
{
inline constexpr u8 MaxWorkerSurvivors = 16;

struct MapGameplayKey
{
	WorldIdentity World;
	MapWorker Worker;
	u32 RequestId = 0;

	bool operator==(const MapGameplayKey&) const = default;
};

struct MapActor
{
	u64 Profile = 0;
	u64 LeaseGeneration = 0;
	EntityRef Body;

	bool operator==(const MapActor&) const = default;
};

struct MapGameplayInput
{
	MapActor Actor;
	u32 ConnectionEpoch = 0;
	UserCommand Command{};

	bool operator==(const MapGameplayInput&) const = default;
};

struct MapGameplayRequest
{
	MapGameplayKey Key;
	u8 InputCount = 0;
};

struct MapActorSample
{
	MapActor Actor;
	ActorSnapshot State;
	std::optional<PortalName> Portal;

	bool operator==(const MapActorSample&) const = default;
};

struct MapGameplayCapture
{
	u32 Tick = 0;
	// Bit i records staging for input i. Each pose reports the sequence that actually ran.
	u16 StagedInputs = 0;
	u8 Count = 0;
	xr_array<MapActorSample, MaxWorkerSurvivors> Roster{};

	[[nodiscard]] xr_span<const MapActorSample> Actors() const noexcept { return xr_span(Roster).first(Count); }
};

struct MapGameplayReply
{
	MapGameplayKey Key;
	std::optional<MapGameplayCapture> Capture;
};

inline constexpr u16 MapGameplayInputSize = 46;
inline constexpr u16 MapActorSampleSize = 63;
inline constexpr u16 MaxMapGameplayInputBytes = MaxWorkerSurvivors * MapGameplayInputSize;
inline constexpr u16 MapPortalSampleSize = 1 + PortalName::Capacity;
inline constexpr u16 MaxMapGameplayReplyBytes = MaxWorkerSurvivors * (MapActorSampleSize + MapPortalSampleSize);

struct MapGameplayPacket
{
	Frame Header{};
	xr_array<u8, MaxMapGameplayReplyBytes> Bytes{};
	u16 Size = 0;

	[[nodiscard]] xr_span<const u8> Payload() const noexcept { return xr_span(Bytes).first(Size); }
};

[[nodiscard]] std::optional<MapGameplayPacket> EncodeMapGameplayRequest(MapGameplayKey, xr_span<const MapGameplayInput>) noexcept;
[[nodiscard]] std::optional<MapGameplayRequest> DecodeMapGameplayRequest(const Frame&) noexcept;
[[nodiscard]] std::optional<xr_array<MapGameplayInput, MaxWorkerSurvivors>> DecodeMapGameplayInputs(
	const MapGameplayRequest&, xr_span<const u8>) noexcept;
[[nodiscard]] std::optional<MapGameplayPacket> EncodeMapGameplayReply(const MapGameplayReply&) noexcept;
[[nodiscard]] std::optional<u16> MapGameplayReplySize(const Frame&, const MapGameplayRequest&) noexcept;
[[nodiscard]] std::optional<MapGameplayReply> DecodeMapGameplayReply(
	const Frame&, const MapGameplayRequest&, xr_span<const u8>) noexcept;
}
