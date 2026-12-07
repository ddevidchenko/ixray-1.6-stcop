#pragma once

#include "WorkerEncounter.h"
#include "WorkerLocalEvents.h"

namespace Multiplayer
{
// A named fixture record is a standalone authored spawn. Keep its class payload for the native reader.
[[nodiscard]] inline std::expected<std::optional<std::size_t>, WorkerLocalError> WorkerEncounterSpawnSlot(xr_span<const u8> Packet)
{
	using namespace WorkerLocalEventEncoding;
	if (Packet.size() <= sizeof(u16) || ReadWord(Packet, 0) != M_SPAWN)
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}
	const auto Body = Packet.subspan(sizeof(u16));
	const auto SectionEnd = std::ranges::find(Body, u8(0));
	if (SectionEnd == Body.end() || SectionEnd == Body.begin() || SectionEnd - Body.begin() >= 64)
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}
	const auto NameAndState = Body.subspan(static_cast<std::size_t>(SectionEnd - Body.begin()) + 1);
	const auto NameEnd = std::ranges::find(NameAndState, u8(0));
	if (NameEnd == NameAndState.end() || NameEnd - NameAndState.begin() >= 256)
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}
	const std::string_view Name(reinterpret_cast<const char*>(NameAndState.data()), static_cast<std::size_t>(NameEnd - NameAndState.begin()));
	const auto Slot = std::ranges::find(WorkerEncounter::FixtureNames, Name);
	if (Slot == WorkerEncounter::FixtureNames.end())
	{
		return std::nullopt;
	}

	const auto Spawn = DecodeWorkerLocalEvent(Packet);
	const auto State = NameAndState.subspan(Name.size() + 1);
	// Game type and point bytes, then position and angle precede the respawn time.
	constexpr std::size_t RespawnOffset = 2 * sizeof(u8) + 6 * sizeof(float);
	constexpr std::size_t PhantomOffset = RespawnOffset + 3 * sizeof(u16);
	if (!Spawn || Spawn->Target != u16(-1) || ReadWord(State, RespawnOffset) != 0 || ReadWord(State, PhantomOffset) != u16(-1))
	{
		return std::unexpected(WorkerLocalError::Malformed);
	}
	return static_cast<std::size_t>(Slot - WorkerEncounter::FixtureNames.begin());
}
}
