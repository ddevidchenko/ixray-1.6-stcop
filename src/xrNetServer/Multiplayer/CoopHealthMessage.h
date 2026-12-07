#pragma once

#include "BoundMessage.h"
#include "CombatantIdentity.h"

namespace Multiplayer::Coop
{
[[nodiscard]] inline constexpr bool IsValidHealth(f32 Value) noexcept
{
	return Value >= 0.f && Value <= 1.f;
}
}

namespace Multiplayer::Wire
{
inline constexpr std::size_t CoopPlayerHealthPayloadSize = sizeof(u16) + 3 * sizeof(u32) + sizeof(f32);
inline constexpr std::size_t CoopPlayerHealthFrameSize = EnvelopeHeaderSize + CoopPlayerHealthPayloadSize;

// Sent only to the client bound to this worker body.
struct CoopPlayerHealth
{
	JoinIdentity Identity;
	u32 MessageSequence;
	EntityRef Body;
	u32 Tick;
	f32 Value;

	bool operator==(const CoopPlayerHealth&) const = default;
};

[[nodiscard]] std::expected<std::size_t, BoundMessageError> EncodeCoopPlayerHealth(const CoopPlayerHealth&, xr_span<u8>) noexcept;
[[nodiscard]] std::expected<CoopPlayerHealth, BoundMessageError> DecodeCoopPlayerHealth(xr_span<const u8>) noexcept;
}
