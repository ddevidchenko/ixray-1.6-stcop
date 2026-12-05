#pragma once

#include "BoundMessage.h"
#include "CombatantIdentity.h"

#include <optional>

namespace Multiplayer::Coop
{
enum class ActionOutcome : u8 { Accepted = 1, Rejected = 2, Expired = 3 };

struct FixedTickActionResult
{
	u32 Id;
	u64 Tick;
	ActionOutcome Outcome;
	u16 Reason = 0;
	std::optional<u64> ShotId;

	bool operator==(const FixedTickActionResult&) const = default;
};

struct ActionResultSubmission
{
	EntityRef Body;
	u32 ConnectionEpoch;
	u64 DemandId;
	FixedTickActionResult Result;

	bool operator==(const ActionResultSubmission&) const = default;
};
}

namespace Multiplayer::Wire
{
namespace Detail
{
inline constexpr std::size_t ActionOutcomeSize = 2 * sizeof(u64) + sizeof(u32) + sizeof(u16) + 2 * sizeof(u8);

[[nodiscard]] std::optional<xr_array<u8, ActionOutcomeSize>> EncodeActionOutcome(const Coop::FixedTickActionResult&) noexcept;
[[nodiscard]] std::optional<Coop::FixedTickActionResult> DecodeActionOutcome(xr_span<const u8, ActionOutcomeSize>) noexcept;
}

inline constexpr std::size_t ActionResultPayloadSize = sizeof(u16) + 2 * sizeof(u32) + Detail::ActionOutcomeSize;
inline constexpr std::size_t ActionResultFrameSize = EnvelopeHeaderSize + ActionResultPayloadSize;

struct PlayerActionResult
{
	JoinIdentity Identity;
	u32 MessageSequence;
	EntityRef Body;
	Coop::FixedTickActionResult Result;

	bool operator==(const PlayerActionResult&) const = default;
};

[[nodiscard]] std::expected<std::size_t, BoundMessageError> EncodeActionResult(const PlayerActionResult&, xr_span<u8>) noexcept;
[[nodiscard]] std::expected<PlayerActionResult, BoundMessageError> DecodeActionResult(xr_span<const u8>) noexcept;
}

