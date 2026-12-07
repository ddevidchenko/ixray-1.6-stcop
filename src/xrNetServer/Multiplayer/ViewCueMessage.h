#pragma once

#include "BoundMessage.h"
#include "CombatantIdentity.h"
#include "CoopViewCue.h"

namespace Multiplayer::Wire
{
// A cue is the section name with a u16 length, then the scale.
inline constexpr std::size_t MaxViewCueRecordSize = sizeof(u16) + Coop::EffectorSection::Capacity - 1 + sizeof(f32);
inline constexpr std::size_t MinViewCuesPayloadSize = sizeof(u16) + 2 * sizeof(u32) + sizeof(u8);
inline constexpr std::size_t MaxViewCuesPayloadSize = MinViewCuesPayloadSize + Coop::MaxViewCues * MaxViewCueRecordSize;
inline constexpr std::size_t MaxViewCuesFrameSize = EnvelopeHeaderSize + MaxViewCuesPayloadSize;

// The view cues the controlled body felt on one worker tick. The coordinator sends them unreliably to the body's
// owner only.
struct PlayerViewCues
{
	JoinIdentity Identity;
	u32 MessageSequence;
	EntityRef Body;
	Coop::ViewCues Cues;

	bool operator==(const PlayerViewCues&) const = default;
};

[[nodiscard]] std::expected<std::size_t, BoundMessageError> EncodeViewCues(const PlayerViewCues&, xr_span<u8>) noexcept;
[[nodiscard]] std::expected<PlayerViewCues, BoundMessageError> DecodeViewCues(xr_span<const u8>) noexcept;
}
