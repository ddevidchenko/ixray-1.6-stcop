#pragma once

#include "BoundMessage.h"
#include "SurvivorEquipment.h"

namespace Multiplayer::Coop::Detail
{
inline constexpr std::size_t SurvivorEquipmentBytes = 20 + EquipmentSection::Capacity;
using SurvivorEquipmentPayload = xr_array<u8, SurvivorEquipmentBytes>;

[[nodiscard]] SurvivorEquipmentPayload EncodeSurvivorEquipment(const SurvivorEquipment&) noexcept;
[[nodiscard]] std::optional<SurvivorEquipment> DecodeSurvivorEquipment(xr_span<const u8, SurvivorEquipmentBytes>) noexcept;
}

namespace Multiplayer::Wire
{
inline constexpr std::size_t CoopPlayerEquipmentPayloadSize = sizeof(u16) + 3 * sizeof(u32) + Coop::Detail::SurvivorEquipmentBytes;
inline constexpr std::size_t CoopPlayerEquipmentFrameSize = EnvelopeHeaderSize + CoopPlayerEquipmentPayloadSize;

struct CoopPlayerEquipment
{
	JoinIdentity Identity;
	u32 MessageSequence;
	EntityRef Body;
	u32 Tick;
	Coop::SurvivorEquipment Value;

	bool operator==(const CoopPlayerEquipment&) const = default;
};

[[nodiscard]] std::expected<std::size_t, BoundMessageError> EncodeCoopPlayerEquipment(const CoopPlayerEquipment&, xr_span<u8>) noexcept;
[[nodiscard]] std::expected<CoopPlayerEquipment, BoundMessageError> DecodeCoopPlayerEquipment(xr_span<const u8>) noexcept;
}
