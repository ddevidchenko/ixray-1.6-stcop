#pragma once

#include "BoundMessage.h"
#include "CombatantIdentity.h"
#include "SurvivorConditions.h"

#include <optional>

namespace Multiplayer::Coop::Detail
{
inline constexpr std::size_t SurvivorConditionBytes = 4 * sizeof(f32);
using SurvivorConditionPayload = xr_array<u8, SurvivorConditionBytes>;

[[nodiscard]] SurvivorConditionPayload EncodeSurvivorConditions(const SurvivorConditions&) noexcept;
[[nodiscard]] std::optional<SurvivorConditions> DecodeSurvivorConditions(xr_span<const u8, SurvivorConditionBytes>) noexcept;
}

namespace Multiplayer::Wire
{
inline constexpr std::size_t CoopPlayerConditionsPayloadSize = sizeof(u16) + 3 * sizeof(u32) + Coop::Detail::SurvivorConditionBytes;
inline constexpr std::size_t CoopPlayerConditionsFrameSize = EnvelopeHeaderSize + CoopPlayerConditionsPayloadSize;

// Each condition belongs to the same worker tick and owning body.
struct CoopPlayerConditions
{
	JoinIdentity Identity;
	u32 MessageSequence;
	EntityRef Body;
	u32 Tick;
	Coop::SurvivorConditions Value;

	bool operator==(const CoopPlayerConditions&) const = default;
};

[[nodiscard]] std::expected<std::size_t, BoundMessageError> EncodeCoopPlayerConditions(const CoopPlayerConditions&, xr_span<u8>) noexcept;
[[nodiscard]] std::expected<CoopPlayerConditions, BoundMessageError> DecodeCoopPlayerConditions(xr_span<const u8>) noexcept;
}
