#pragma once

#include "ActionResult.h"
#include "CombatantSnapshot.h"
#include "CoopWorkerGameplay.h"
#include "CoopPortalEntry.h"
#include "CoopViewCue.h"

#include <algorithm>

namespace Multiplayer::Coop::Ipc
{
inline constexpr u8 MaxWorkerSurvivors = 16;
// The map capture and one client's roster have independent limits.
inline constexpr u8 MaxWorkerNpcs = 128;
inline constexpr u8 MaxWorkerStalkers = MaxWorkerNpcs;

[[nodiscard]] constexpr bool FitsWorkerNpcRoster(std::size_t Stalkers, std::size_t Mutants) noexcept
{
	return Stalkers <= MaxWorkerNpcs && Mutants <= MaxWorkerNpcs - Stalkers;
}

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

inline constexpr u8 MaxMapActions = MaxWorkerSurvivors * MaxInputActions;

struct MapActionInput
{
	MapActor Actor;
	u32 ConnectionEpoch;
	InputAction Action;

	bool operator==(const MapActionInput&) const = default;
};

struct MapActionReceipt
{
	MapActor Actor;
	u32 ConnectionEpoch;
	u64 DemandId;

	bool operator==(const MapActionReceipt&) const = default;
};

struct MapActionBatch
{
	xr_span<const MapActionInput> Inputs{};
	xr_span<const MapActionReceipt> Receipts{};
};

struct MapGameplayRequest
{
	MapGameplayKey Key;
	u8 InputCount = 0;
	u8 ActionCount = 0;
	u8 ReceiptCount = 0;
};

struct MapGameplayInputs
{
	xr_array<MapGameplayInput, MaxWorkerSurvivors> Movement{};
	xr_array<MapActionInput, MaxMapActions> Actions{};
	xr_array<MapActionReceipt, MaxWorkerSurvivors> Receipts{};
};

struct MapActorSample
{
	MapActor Actor;
	ActorSnapshot State;
	std::optional<PortalName> Portal;
	std::optional<ActionResultSubmission> ActionResult;
	ViewCues Cues;

	bool operator==(const MapActorSample&) const = default;
};

struct MapGameplayCapture
{
	u32 Tick = 0;
	// Bit i records staging for input i. Each pose reports the sequence that actually ran.
	u16 StagedInputs = 0;
	u8 Count = 0;
	xr_array<MapActorSample, MaxWorkerSurvivors> Roster{};
	u8 StalkerCount = 0;
	xr_array<Wire::StalkerCombatantSnapshot, MaxWorkerStalkers> PublicStalkers{};
	u8 MutantCount = 0;
	xr_array<Wire::MutantCombatantSnapshot, MaxWorkerNpcs> PublicMutants{};

	[[nodiscard]] xr_span<const MapActorSample> Actors() const noexcept { return xr_span(Roster).first(Count); }
	[[nodiscard]] xr_span<const Wire::StalkerCombatantSnapshot> Stalkers() const noexcept { return xr_span(PublicStalkers).first(StalkerCount); }
	[[nodiscard]] xr_span<const Wire::MutantCombatantSnapshot> Mutants() const noexcept { return xr_span(PublicMutants).first(MutantCount); }
};

struct MapGameplayReply
{
	MapGameplayKey Key;
	std::optional<MapGameplayCapture> Capture;
};

inline constexpr u16 MapGameplayInputSize = 46;
inline constexpr u16 MapActorSampleSize = 171;
inline constexpr u16 MaxMapGameplayInputBytes = MaxWorkerSurvivors * MapGameplayInputSize;
inline constexpr u16 MapPortalSampleSize = 1 + PortalName::Capacity;
inline constexpr u16 MapActionInputSize = 40;
inline constexpr u16 MapActionReceiptSize = 38;
inline constexpr u16 MapActionResultSize = 1 + sizeof(u32) + sizeof(u64) + Wire::Detail::ActionOutcomeSize;
inline constexpr u16 MaxMapGameplayRequestBytes =
	MaxMapGameplayInputBytes + MaxMapActions * MapActionInputSize + MaxWorkerSurvivors * MapActionReceiptSize;
inline constexpr u16 MapViewCueSize = 1 + EffectorSection::Capacity + sizeof(f32);
inline constexpr u16 MaxMapGameplayReplyBytes =
	MaxWorkerSurvivors * (MapActorSampleSize + MapPortalSampleSize + MapActionResultSize + MaxViewCues * MapViewCueSize) +
	MaxWorkerNpcs * std::max(Wire::StalkerCombatantRecordSize, Wire::MutantCombatantRecordSize);
inline constexpr u16 MaxMapGameplayPacketBytes = std::max(MaxMapGameplayRequestBytes, MaxMapGameplayReplyBytes);

struct MapGameplayPacket
{
	Frame Header{};
	xr_array<u8, MaxMapGameplayPacketBytes> Bytes{};
	u16 Size = 0;

	[[nodiscard]] xr_span<const u8> Payload() const noexcept { return xr_span(Bytes).first(Size); }
};

[[nodiscard]] std::optional<MapGameplayPacket> EncodeMapGameplayRequest(MapGameplayKey, xr_span<const MapGameplayInput>, MapActionBatch = {}) noexcept;
[[nodiscard]] std::optional<MapGameplayRequest> DecodeMapGameplayRequest(const Frame&) noexcept;
[[nodiscard]] std::optional<xr_array<MapGameplayInput, MaxWorkerSurvivors>> DecodeMapGameplayInputs(
	const MapGameplayRequest&, xr_span<const u8>) noexcept;
[[nodiscard]] std::optional<u16> MapGameplayRequestSize(const MapGameplayRequest&) noexcept;
[[nodiscard]] std::optional<MapGameplayInputs> DecodeMapGameplayBatch(const MapGameplayRequest&, xr_span<const u8>) noexcept;
[[nodiscard]] std::optional<MapGameplayPacket> EncodeMapGameplayReply(const MapGameplayReply&) noexcept;
[[nodiscard]] std::optional<u16> MapGameplayReplySize(const Frame&, const MapGameplayRequest&) noexcept;
[[nodiscard]] std::optional<MapGameplayReply> DecodeMapGameplayReply(
	const Frame&, const MapGameplayRequest&, xr_span<const u8>) noexcept;
}
