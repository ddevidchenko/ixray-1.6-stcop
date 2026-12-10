#pragma once

#include "CombatantIdentity.h"
#include "SnapshotBatch.h"

#include <algorithm>
#include <variant>

namespace Multiplayer::Wire
{
enum class SnapshotStance : u8
{
	Standing = 0,
	Crouched = 1,
};

inline constexpr u8 SnapshotAirborne = 0x01;
inline constexpr u8 SnapshotSprinting = 0x02;
inline constexpr u8 SnapshotSpawnProtected = 0x04;
inline constexpr u8 SnapshotStalkerDead = 0x08;
inline constexpr u8 SnapshotMutantDead = 0x08;

enum class SnapshotMutantVisibility : u8
{
	Visible = 0,
	Cloaked = 0x10,
	Hidden = 0x20,
};

inline constexpr u8 SnapshotMutantVisibilityMask =
	static_cast<u8>(SnapshotMutantVisibility::Cloaked) | static_cast<u8>(SnapshotMutantVisibility::Hidden);

enum class SnapshotWeaponAction : u8
{
	Idle = 0,
	Firing = 1,
	Reloading = 2,
	Equipping = 3,
	Holstering = 4,
};

struct PublicCombatantState
{
	ParticipantId Participant;
	EntityRef Body;
	u32 BodyProfileId;
	xr_array<f32, 3> Position;
	xr_array<f32, 3> Velocity;
	u16 BodyYaw;
	u16 AimYaw;
	s16 AimPitch;
	SnapshotStance Stance;
	u8 Flags;
	u32 WeaponProfileId;
	SnapshotWeaponAction WeaponAction;
	u32 WeaponActionStartTick;
	u32 SpawnProtectionEndTick;

	bool operator==(const PublicCombatantState&) const = default;
};

struct HumanCombatantSnapshot
{
	PublicCombatantState State;

	bool operator==(const HumanCombatantSnapshot&) const = default;
};

struct SnapshotAnimationChannel
{
	u16 SemanticId;
	u16 Phase;
	u32 StartTick;

	bool operator==(const SnapshotAnimationChannel&) const = default;
};

enum class SnapshotRootMotion : u8
{
	Simulation = 0,
	AnimationDriven = 1,
};

enum class SnapshotTraversal : u8
{
	None = 0,
	ClimbingUp = 1,
	ClimbingDown = 2,
};

struct StalkerCombatantSnapshot
{
	PublicCombatantState State;
	u32 AnimationProfileId;
	SnapshotAnimationChannel Locomotion;
	SnapshotAnimationChannel Action;
	SnapshotRootMotion RootMotion;
	SnapshotTraversal Traversal;
	u32 TraversalLinkId;

	[[nodiscard]] bool IsDead() const noexcept { return (State.Flags & SnapshotStalkerDead) != 0; }
	bool operator==(const StalkerCombatantSnapshot&) const = default;
};

struct MutantCombatantSnapshot
{
	PublicCombatantState State;
	u32 AnimationProfileId;
	SnapshotAnimationChannel Locomotion;
	SnapshotAnimationChannel Action;
	SnapshotRootMotion RootMotion;
	s16 BodyPitch;
	s16 BodyRoll;

	[[nodiscard]] bool IsDead() const noexcept { return (State.Flags & SnapshotMutantDead) != 0; }
	[[nodiscard]] SnapshotMutantVisibility Visibility() const noexcept
	{
		return static_cast<SnapshotMutantVisibility>(State.Flags & SnapshotMutantVisibilityMask);
	}
	bool operator==(const MutantCombatantSnapshot&) const = default;
};

using CombatantSnapshot = std::variant<HumanCombatantSnapshot, StalkerCombatantSnapshot, MutantCombatantSnapshot>;

[[nodiscard]] inline const PublicCombatantState& GetPublicCombatantState(const CombatantSnapshot& Snapshot) noexcept
{
	return std::visit([](const auto& Typed) noexcept -> const PublicCombatantState& { return Typed.State; }, Snapshot);
}

[[nodiscard]] bool HasCombatantIdentityConflict(const PublicCombatantState& State, xr_span<const CombatantSnapshot> Records) noexcept;

enum class CombatantRecordError
{
	UnknownKind,
	InvalidSize,
	InvalidFields,
	OutputTooSmall,
};

inline constexpr std::size_t HumanCombatantRecordSize = 63;
inline constexpr std::size_t StalkerCombatantRecordSize = 89;
inline constexpr std::size_t MutantCombatantRecordSize = 88;
inline constexpr std::size_t MaxCombatantRecordSize =
	std::max({HumanCombatantRecordSize, StalkerCombatantRecordSize, MutantCombatantRecordSize});

[[nodiscard]] constexpr std::size_t CombatantRecordBodySize(SnapshotRecordKind Kind) noexcept
{
	switch (Kind)
	{
	case SnapshotRecordKind::HumanCombatant: return HumanCombatantRecordSize;
	case SnapshotRecordKind::StalkerCombatant: return StalkerCombatantRecordSize;
	case SnapshotRecordKind::MutantCombatant: return MutantCombatantRecordSize;
	}
	return 0;
}

[[nodiscard]] std::expected<CombatantSnapshot, CombatantRecordError> DecodeCombatantSnapshot(SnapshotRecordView Record) noexcept;

// Success returns a view borrowing the written portion of Output. Failure leaves Output unchanged.
[[nodiscard]] std::expected<SnapshotRecordView, CombatantRecordError> EncodeCombatantSnapshot(const HumanCombatantSnapshot& Snapshot,
	xr_span<u8> Output) noexcept;
[[nodiscard]] std::expected<SnapshotRecordView, CombatantRecordError> EncodeCombatantSnapshot(const StalkerCombatantSnapshot& Snapshot,
	xr_span<u8> Output) noexcept;

[[nodiscard]] std::expected<SnapshotRecordView, CombatantRecordError> EncodeCombatantSnapshot(const MutantCombatantSnapshot& Snapshot,
	xr_span<u8> Output) noexcept;

class CombatantSnapshotBatch
{
public:
	// Decodes and owns every public combatant in the datagram before exposing the batch.
	[[nodiscard]] static std::expected<CombatantSnapshotBatch, BoundMessageError> Decode(xr_span<const u8> Bytes) noexcept;

	[[nodiscard]] const SnapshotBatchHeader& GetHeader() const noexcept { return Header; }
	[[nodiscard]] xr_span<const CombatantSnapshot> GetRecords() const noexcept { return xr_span(Records).first(Count); }

private:
	explicit CombatantSnapshotBatch(SnapshotBatchHeader Header) noexcept : Header(Header) {}

	SnapshotBatchHeader Header;
	xr_array<CombatantSnapshot, MaxSnapshotRecords> Records{};
	std::size_t Count = 0;
};
}
