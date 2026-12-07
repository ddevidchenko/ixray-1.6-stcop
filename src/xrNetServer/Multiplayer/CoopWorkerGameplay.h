#pragma once

#include "SurvivorConditions.h"
#include "SurvivorEquipment.h"

#include "CoopWorkerIpc.h"
#include "CoopOwnerInventory.h"
#include "PlayerInput.h"

namespace Multiplayer::Coop::Ipc
{
enum class GameplayOperation : u8 { BindInput = 1, SubmitInput, ReadActor, ReadInventory };

struct GameplayAddress
{
	TransferSubject Subject;
	MapLease Lease;
	EntityRef Body;
	u32 ConnectionEpoch = 0;
	u32 RequestId = 0;
	GameplayOperation Operation = GameplayOperation::ReadActor;

	bool operator==(const GameplayAddress&) const = default;
};

struct GameplayRequest
{
	GameplayAddress Address;
	UserCommand Input{};

	bool operator==(const GameplayRequest&) const = default;
};

struct ActorSnapshot
{
	u32 Tick = 0;
	xr_array<f32, 3> Position{};
	xr_array<f32, 3> Velocity{};
	f32 Yaw = 0;
	f32 Pitch = 0;
	std::optional<u32> LastAppliedInput;
	bool Alive = false;
	std::optional<f32> Health;
	std::optional<SurvivorConditions> Conditions;
	std::optional<SurvivorEquipment> Equipment;
	u32 WeaponProfileId = 0;

	bool operator==(const ActorSnapshot&) const = default;
};

struct GameplayReply
{
	GameplayAddress Address;
	bool Accepted = false;
	std::optional<ActorSnapshot> Snapshot;
	std::optional<OwnerInventoryItems> Inventory;

	bool operator==(const GameplayReply&) const = default;
};

inline constexpr std::size_t ActorSnapshotSize = 144;
using ActorSnapshotPayload = xr_array<u8, ActorSnapshotSize>;

[[nodiscard]] Frame EncodeGameplayRequest(const GameplayRequest&) noexcept;
[[nodiscard]] std::optional<GameplayRequest> DecodeGameplayRequest(xr_span<const u8>) noexcept;
[[nodiscard]] Frame EncodeGameplayReply(const GameplayReply&) noexcept;
[[nodiscard]] ActorSnapshotPayload EncodeActorSnapshot(const ActorSnapshot&) noexcept;
[[nodiscard]] std::optional<u16> GameplayReplySize(const Frame&, const GameplayAddress&) noexcept;
[[nodiscard]] std::optional<GameplayReply> DecodeGameplayReply(const Frame&, const GameplayAddress&, xr_span<const u8>) noexcept;

namespace Detail
{
inline constexpr std::size_t GameplayInputSize = 16;
void WriteGameplayInput(const UserCommand&, xr_span<u8, GameplayInputSize>) noexcept;
[[nodiscard]] std::optional<UserCommand> ReadGameplayInput(xr_span<const u8, GameplayInputSize>) noexcept;
[[nodiscard]] u8 ActorSnapshotFlags(const ActorSnapshot&) noexcept;
[[nodiscard]] std::optional<ActorSnapshot> ReadActorSnapshot(u32 Tick, u8 Flags, xr_span<const u8>) noexcept;
}

}
