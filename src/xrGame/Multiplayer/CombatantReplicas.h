#pragma once

#include "../../xrNetServer/Multiplayer/CombatantIdentity.h"
#include "../../xrNetServer/Multiplayer/JoinTypes.h"
#include "../../xrNetServer/Multiplayer/SerialSequence.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <algorithm>
#include <expected>
#include <optional>
#include <type_traits>

namespace Multiplayer
{
enum class ReplicaBodyState
{
	Invalid,
	Unknown,
	Stale,
	Conflict,
	Current,
};

struct ReplicaBodyIdentity
{
	ParticipantId Participant;
	EntityRef Body;
};

enum class ReplicaBaselineError
{
	WorldMismatch,
	InvalidBody,
	StaleBody,
	ConflictingBody,
	StaleCapture,
	ApplicationFailed,
};

struct ReplicaSnapshot
{
	JoinIdentity Identity;
	ParticipantId Participant;
	EntityRef Body;
	u32 ServerTick;
	u32 RequiredEventWatermark;
};

enum class ReplicaSnapshotError
{
	IdentityMismatch,
	InvalidReference,
	UnknownReference,
	StaleReference,
	ConflictingReference,
	StaleTick,
	EventsPending,
	AmbiguousWatermark,
	ApplicationFailed,
};

using RetiredCombatantGenerations = xr_array<u32, InvalidObjectId>;

// The owner serializes operations and keeps the retirement storage exclusive for this registry's lifetime.
class CombatantReplicas
{
public:
	CombatantReplicas(WorldIdentity Identity, xr_span<u32, InvalidObjectId> RetiredGenerations) noexcept
		: Identity(Identity), RetiredGenerations(RetiredGenerations)
	{
		std::ranges::fill(RetiredGenerations, 0u);
	}
	CombatantReplicas(const CombatantReplicas&) = delete;
	CombatantReplicas& operator=(const CombatantReplicas&) = delete;

	[[nodiscard]] WorldIdentity GetWorldIdentity() const noexcept { return Identity; }

	// Validate a complete replacement before invoking the atomic world callback. The callback must not reenter.
	template <class Applier>
		requires std::is_nothrow_invocable_r_v<bool, Applier&>
	[[nodiscard]] std::expected<void, ReplicaBaselineError> ReplaceFromBaseline(WorldIdentity World, u32 CaptureTick,
		xr_span<const ReplicaBodyIdentity> Bodies, Applier&& ApplyState) noexcept
	{
		if (Identity.ServerSession == 0 || World != Identity)
		{
			return std::unexpected(ReplicaBaselineError::WorldMismatch);
		}
		if (Bodies.size() > Active.size())
		{
			return std::unexpected(ReplicaBaselineError::InvalidBody);
		}
		if ((AppliedCaptureTick && !IsSequenceCurrentOrNewer(CaptureTick, *AppliedCaptureTick)) ||
			std::ranges::any_of(Active, [CaptureTick](const Entry& Current)
			{
				return Current.AppliedSnapshotTick && !IsSequenceCurrentOrNewer(CaptureTick, *Current.AppliedSnapshotTick);
			}))
		{
			return std::unexpected(ReplicaBaselineError::StaleCapture);
		}

		xr_array<Entry, MaxCombatants> Next{};
		for (std::size_t Index = 0; Index < Bodies.size(); ++Index)
		{
			const auto& [Participant, Body] = Bodies[Index];
			switch (Classify(World, Participant, Body))
			{
			case ReplicaBodyState::Invalid:
				return std::unexpected(ReplicaBaselineError::InvalidBody);
			case ReplicaBodyState::Stale:
				return std::unexpected(ReplicaBaselineError::StaleBody);
			case ReplicaBodyState::Conflict:
				return std::unexpected(ReplicaBaselineError::ConflictingBody);
			case ReplicaBodyState::Unknown:
			case ReplicaBodyState::Current:
				break;
			}
			if (std::ranges::any_of(xr_span(Next).first(Index), [Participant, Slot = Body.ObjectId](const Entry& Other)
			{
				return Other.Participant == Participant || Other.Body.ObjectId == Slot;
			}))
			{
				return std::unexpected(ReplicaBaselineError::ConflictingBody);
			}

			const auto Previous = std::ranges::find(Active, Participant, &Entry::Participant);
			if (Previous != Active.end() && !Previous->Matches(Participant, Body) &&
				(Body.Generation <= Previous->Body.Generation || Body.LifeId <= Previous->Body.LifeId))
			{
				return std::unexpected(ReplicaBaselineError::StaleBody);
			}
			Next[Index] = {Participant, Body, CaptureTick};
		}

		const bool Applied = ApplyState();
		if (!Applied)
		{
			return std::unexpected(ReplicaBaselineError::ApplicationFailed);
		}
		const auto Replacement = xr_span(Next).first(Bodies.size());
		for (const auto& Previous : Active)
		{
			if (Previous.Participant.IsAssigned() && std::ranges::none_of(Replacement, [&Previous](const Entry& Candidate)
			{
				return Candidate.Matches(Previous.Participant, Previous.Body);
			}))
			{
				RetiredGenerations[Previous.Body.ObjectId] = Previous.Body.Generation;
			}
		}
		Active = Next;
		AppliedCaptureTick = CaptureTick;
		return {};
	}

	// The owner calls this for trusted baseline or lifecycle data and supplies the tick of any imported state.
	[[nodiscard]] bool RegisterBody(WorldIdentity World, ParticipantId Participant, EntityRef Body,
		std::optional<u32> AppliedStateTick = std::nullopt) noexcept
	{
		const auto State = Classify(World, Participant, Body);
		if (State == ReplicaBodyState::Current)
		{
			return true;
		}
		if (State != ReplicaBodyState::Unknown || std::ranges::any_of(Active, [Participant, ObjectId = Body.ObjectId](const Entry& Other)
		{
			return Other.Participant == Participant || Other.Body.ObjectId == ObjectId;
		}))
		{
			return false;
		}

		const auto Available = std::ranges::find(Active, ParticipantId{}, &Entry::Participant);
		if (Available == Active.end())
		{
			return false;
		}
		*Available = {Participant, Body, AppliedStateTick};
		return true;
	}

	[[nodiscard]] bool Despawn(WorldIdentity World, ParticipantId Participant, EntityRef Body) noexcept
	{
		return Remove(World, Participant, Body, true);
	}

	// Reliable visibility exits release the presentation slot. A subsequent
	// reliable spawn sets the pose tick fence for the returning lifetime.
	[[nodiscard]] bool Hide(WorldIdentity World, ParticipantId Participant, EntityRef Body) noexcept
	{
		return Remove(World, Participant, Body, false);
	}

	// Read the identity state before applying snapshot data.
	[[nodiscard]] ReplicaBodyState Classify(WorldIdentity World, ParticipantId Participant, EntityRef Body) const noexcept
	{
		if (!HasValidIdentity(World, Participant, Body))
		{
			return ReplicaBodyState::Invalid;
		}
		if (Body.Generation <= RetiredGenerations[Body.ObjectId])
		{
			return ReplicaBodyState::Stale;
		}

		if (const auto Slot = FindSlot(Body.ObjectId))
		{
			const auto& Entry = Active[*Slot];
			if (Entry.Matches(Participant, Body))
			{
				return ReplicaBodyState::Current;
			}
			if (Body.Generation < Entry.Body.Generation)
			{
				return ReplicaBodyState::Stale;
			}
			if (Body.Generation == Entry.Body.Generation)
			{
				return ReplicaBodyState::Conflict;
			}
		}
		return ReplicaBodyState::Unknown;
	}

	// After synchronization, the owner supplies the current receiver and locally applied event frontier.
	// ApplyState applies the complete update atomically and does not reenter this registry.
	template <class Applier>
		requires std::is_nothrow_invocable_r_v<bool, Applier&>
	[[nodiscard]] std::expected<void, ReplicaSnapshotError> ApplyLiveSnapshot(JoinIdentity Receiver, std::optional<u32> AppliedWatermark,
		const ReplicaSnapshot& Snapshot, Applier&& ApplyState) noexcept
	{
		const WorldIdentity World{Receiver.ServerSession, Receiver.WorldEpoch};
		if (!Receiver.IsBound() || Snapshot.Identity != Receiver || World != Identity)
		{
			return std::unexpected(ReplicaSnapshotError::IdentityMismatch);
		}

		switch (Classify(World, Snapshot.Participant, Snapshot.Body))
		{
		case ReplicaBodyState::Invalid:
			return std::unexpected(ReplicaSnapshotError::InvalidReference);
		case ReplicaBodyState::Unknown:
			return std::unexpected(ReplicaSnapshotError::UnknownReference);
		case ReplicaBodyState::Stale:
			return std::unexpected(ReplicaSnapshotError::StaleReference);
		case ReplicaBodyState::Conflict:
			return std::unexpected(ReplicaSnapshotError::ConflictingReference);
		case ReplicaBodyState::Current:
			break;
		}

		const auto ServerTick = Snapshot.ServerTick;
		auto& AppliedTick = Active[*FindSlot(Snapshot.Body.ObjectId)].AppliedSnapshotTick;
		if (AppliedTick && !IsSequenceNewer(ServerTick, *AppliedTick))
		{
			return std::unexpected(ReplicaSnapshotError::StaleTick);
		}
		if (!AppliedWatermark || IsSequenceNewer(Snapshot.RequiredEventWatermark, *AppliedWatermark))
		{
			return std::unexpected(ReplicaSnapshotError::EventsPending);
		}
		if (!IsSequenceCurrentOrNewer(*AppliedWatermark, Snapshot.RequiredEventWatermark))
		{
			return std::unexpected(ReplicaSnapshotError::AmbiguousWatermark);
		}
		const bool Applied = ApplyState();
		if (!Applied)
		{
			return std::unexpected(ReplicaSnapshotError::ApplicationFailed);
		}
		AppliedTick = ServerTick;
		return {};
	}

	// Only an owner-accepted world transition resets the retirement history.
	[[nodiscard]] bool AdvanceWorld(u32 Epoch) noexcept
	{
		if (Identity.ServerSession == 0 || Epoch <= Identity.WorldEpoch)
		{
			return false;
		}

		Identity.WorldEpoch = Epoch;
		Active = {};
		AppliedCaptureTick.reset();
		std::ranges::fill(RetiredGenerations, 0u);
		return true;
	}

private:
	bool Remove(WorldIdentity World, ParticipantId Participant, EntityRef Body, bool Retire) noexcept
	{
		if (!HasValidIdentity(World, Participant, Body))
		{
			return false;
		}
		const auto Slot = FindSlot(Body.ObjectId);
		if (!Slot || !Active[*Slot].Matches(Participant, Body))
		{
			return false;
		}

		if (Retire)
		{
			RetiredGenerations[Body.ObjectId] = Body.Generation;
		}
		Active[*Slot] = {};
		return true;
	}

	struct Entry
	{
		ParticipantId Participant;
		EntityRef Body;
		std::optional<u32> AppliedSnapshotTick;

		[[nodiscard]] bool Matches(ParticipantId Owner, EntityRef Reference) const noexcept
		{
			return Participant == Owner && Body == Reference;
		}
	};

	[[nodiscard]] bool HasValidIdentity(WorldIdentity World, ParticipantId Participant, EntityRef Body) const noexcept
	{
		return Identity.ServerSession != 0 && World == Identity && Participant.IsAssigned() && Body.IsAssigned();
	}

	[[nodiscard]] std::optional<std::size_t> FindSlot(u16 ObjectId) const noexcept
	{
		const auto Match = std::ranges::find_if(Active, [ObjectId](const Entry& Other) { return Other.Body.ObjectId == ObjectId; });
		if (Match == Active.end())
		{
			return std::nullopt;
		}
		return static_cast<std::size_t>(Match - Active.begin());
	}

	WorldIdentity Identity;
	const xr_span<u32, InvalidObjectId> RetiredGenerations;
	xr_array<Entry, MaxCombatants> Active{};
	std::optional<u32> AppliedCaptureTick;
};
}
