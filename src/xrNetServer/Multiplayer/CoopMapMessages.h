#pragma once

#include "ClientJoin.h"
#include "CombatantSnapshot.h"
#include "CoopLanAdmission.h"

namespace Multiplayer::Coop
{
inline constexpr u32 CoopSurvivorBodyProfile = 1;

// Decoded map strings borrow the packet.
struct LanMapAssignment
{
	LanGrant Grant;
	EntityRef Body;
	xr_string_view MapName;
	xr_string_view MapVersion;

	[[nodiscard]] JoinIdentity Peer() const noexcept
	{
		return {Grant.Survivor.World.ServerSession, Grant.Survivor.World.WorldEpoch, Grant.ConnectionEpoch};
	}
};

[[nodiscard]] bool IsPlayableMapVersion(xr_string_view) noexcept;
[[nodiscard]] std::optional<std::size_t> EncodeLanMapAssignment(const LanMapAssignment&, xr_span<u8>) noexcept;
[[nodiscard]] std::optional<LanMapAssignment> DecodeLanMapAssignment(xr_span<const u8>) noexcept;
[[nodiscard]] std::optional<std::size_t> EncodeCoopControlReady(Wire::ServerJoinBarrier, xr_span<u8>) noexcept;
[[nodiscard]] std::optional<Wire::ServerJoinBarrier> DecodeCoopControlReady(xr_span<const u8>) noexcept;

inline constexpr std::size_t CatchUpSpawnHeaderSize = 3 * sizeof(u32) + sizeof(u64) + sizeof(u8);
inline constexpr std::size_t MaxCatchUpSpawnFrameSize =
	Wire::EnvelopeHeaderSize + CatchUpSpawnHeaderSize + Wire::MaxCombatantRecordSize;

enum class CatchUpCombatantChange
{
	Spawn,
	StalkerDeath,
	MutantDeath,
};

struct CatchUpCombatantEvent
{
	JoinIdentity Identity;
	u32 MessageSequence;
	u32 BaselineId;
	u32 StateEventSequence;
	u64 EventId;
	u32 ServerTick;
	Wire::CombatantSnapshot Snapshot;
	CatchUpCombatantChange Change = CatchUpCombatantChange::Spawn;
};

using CatchUpSpawn = CatchUpCombatantEvent;

[[nodiscard]] std::optional<std::size_t> EncodeCatchUpCombatant(const CatchUpCombatantEvent&, xr_span<u8>) noexcept;
[[nodiscard]] std::optional<CatchUpCombatantEvent> DecodeCatchUpCombatant(xr_span<const u8>) noexcept;

[[nodiscard]] std::optional<std::size_t> EncodeCatchUpSpawn(const CatchUpSpawn&, xr_span<u8>) noexcept;
[[nodiscard]] std::optional<CatchUpSpawn> DecodeCatchUpSpawn(xr_span<const u8>) noexcept;
}
