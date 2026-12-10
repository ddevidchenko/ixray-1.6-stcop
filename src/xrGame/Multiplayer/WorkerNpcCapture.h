#pragma once

#include "WorkerStalkerCapture.h"
#include "WorkerFixedTickDriver.h"

namespace Multiplayer::Coop
{
using WorkerMutantVisibility = Wire::SnapshotMutantVisibility;

struct WorkerMutantObservation
{
	WorkerObjectLifetime Life;
	WorkerNpcProfile Profile;
	xr_array<f32, 3> Position{};
	f32 BodyYaw = 0.f;
	f32 BodyPitch = 0.f;
	f32 BodyRoll = 0.f;
	f32 AimYaw = 0.f;
	f32 AimPitch = 0.f;
	WorkerMutantVisibility Visibility = WorkerMutantVisibility::Visible;
	bool Alive = true;
	bool Airborne = false;
	bool AnimationDriven = false;
	u32 TransformRevision = 0;
	WorkerNpcMotion Locomotion{};
	WorkerNpcMotion Action{};
};

// A mixed roster replaces both images only after validating their common capacity and identities.
class WorkerNpcCapture
{
public:
	[[nodiscard]] bool Commit(u64 Tick, xr_span<const WorkerStalkerObservation> Stalkers,
		xr_span<const WorkerMutantObservation> Mutants) noexcept
	{
		using namespace WorkerNpcPose;
		if ((Completed && Tick <= *Completed) || !Ipc::FitsWorkerNpcRoster(Stalkers.size(), Mutants.size()))
		{
			return false;
		}

		decltype(MutantRecords) Next{};
		decltype(MotionHistory) NextMotionHistory{};
		for (std::size_t Index = 0; Index < Mutants.size(); ++Index)
		{
			const auto& Sample = Mutants[Index];
			const auto SameSlot = [&](const auto& Entry) { return Entry.Life.Id == Sample.Life.Id; };
			if (!IsValid(Sample) || std::ranges::any_of(Stalkers, SameSlot) ||
				std::ranges::any_of(Mutants.first(Index), SameSlot))
			{
				return false;
			}

			const auto* Prior = FindMutant(Sample.Life);
			const auto* Before = Prior ? &MotionHistory[Prior - MutantRecords.data()] : nullptr;
			const auto BodyProfile = Prior ? Prior->State.BodyProfileId : Sample.Profile.Body;
			const auto AnimationProfile = Prior ? Prior->AnimationProfileId : Sample.Profile.Animation;
			if (!BodyProfile || !AnimationProfile)
			{
				return false;
			}

			const auto Birth = static_cast<u32>(Sample.Life.Birth);
			const bool Dead = !Sample.Alive || (Prior && Prior->IsDead());
			const auto Flags = Dead ? Wire::SnapshotMutantDead :
				static_cast<u8>(static_cast<u8>(Sample.Visibility) | (Sample.Airborne ? Wire::SnapshotAirborne : 0));
			auto& Record = Next[Index];
			Record.State = {.Participant = CoopNpcParticipant(Sample.Life.Id), .Body = {Sample.Life.Id, Birth, Birth},
				.BodyProfileId = BodyProfile, .Position = Sample.Position, .BodyYaw = EncodeYaw(Sample.BodyYaw),
				.AimYaw = EncodeYaw(Sample.AimYaw), .AimPitch = EncodePitch(Sample.AimPitch),
				.Stance = Wire::SnapshotStance::Standing, .Flags = Flags};
			Record.AnimationProfileId = AnimationProfile;
			Record.BodyPitch = EncodePitch(Sample.BodyPitch);
			Record.BodyRoll = static_cast<s16>(EncodeYaw(Sample.BodyRoll));
			auto& History = NextMotionHistory[Index];
			History.TransformRevision = Sample.TransformRevision;
			if (!Dead)
			{
				// Velocity describes the actual displacement of this life over the fixed step.
				if (Before && Tick - *Completed == 1 && Before->TransformRevision == Sample.TransformRevision)
				{
					for (std::size_t Axis = 0; Axis < Sample.Position.size(); ++Axis)
					{
						const auto Velocity = (Sample.Position[Axis] - Prior->State.Position[Axis]) / WorkerFixedTickDriver::TickSeconds;
						if (!std::isfinite(Velocity))
						{
							return false;
						}
						Record.State.Velocity[Axis] = Velocity;
					}
				}

				Record.Locomotion = PackMotion(Sample.Locomotion, Tick, Prior ? Prior->Locomotion : Wire::SnapshotAnimationChannel{},
					Before ? Before->Motion.Locomotion : PlaybackKey{}, History.Motion.Locomotion);
				Record.Action = PackMotion(Sample.Action, Tick, Prior ? Prior->Action : Wire::SnapshotAnimationChannel{},
					Before ? Before->Motion.Action : PlaybackKey{}, History.Motion.Action);
				if (Sample.AnimationDriven && (Record.Locomotion.SemanticId || Record.Action.SemanticId))
				{
					Record.RootMotion = Wire::SnapshotRootMotion::AnimationDriven;
				}
			}
		}

		if (!StalkerCapture.Commit(Tick, Stalkers))
		{
			return false;
		}
		MutantRecords = Next;
		MotionHistory = NextMotionHistory;
		MutantCount = Mutants.size();
		Completed = Tick;
		return true;
	}

	[[nodiscard]] xr_span<const Wire::StalkerCombatantSnapshot> ReadStalkers(u32 Tick) const noexcept
	{
		return StalkerCapture.Read(Tick);
	}

	[[nodiscard]] xr_span<const Wire::MutantCombatantSnapshot> ReadMutants(u32 Tick) const noexcept
	{
		return Completed && static_cast<u32>(*Completed) == Tick ? xr_span(MutantRecords).first(MutantCount) :
			xr_span<const Wire::MutantCombatantSnapshot>{};
	}

	[[nodiscard]] const Wire::StalkerCombatantSnapshot* FindStalker(WorkerObjectLifetime Life) const noexcept
	{
		return StalkerCapture.Find(Life);
	}

	[[nodiscard]] const Wire::MutantCombatantSnapshot* FindMutant(WorkerObjectLifetime Life) const noexcept
	{
		const auto Active = xr_span(MutantRecords).first(MutantCount);
		const auto Found = std::ranges::find_if(Active, [&](const auto& Entry) {
			return Entry.State.Body.ObjectId == Life.Id && Entry.State.Body.Generation == Life.Birth;
		});
		return Found == Active.end() ? nullptr : &*Found;
	}

private:
	static bool IsValid(const WorkerMutantObservation& Sample) noexcept
	{
		const auto Finite = [](f32 Component) { return std::isfinite(Component); };
		return Sample.Life.IsAssigned() && Sample.Life.Birth <= std::numeric_limits<u32>::max() &&
			(Sample.Visibility == WorkerMutantVisibility::Visible || Sample.Visibility == WorkerMutantVisibility::Cloaked ||
				Sample.Visibility == WorkerMutantVisibility::Hidden) &&
			Finite(Sample.BodyYaw) && Finite(Sample.BodyPitch) && Finite(Sample.BodyRoll) &&
			Finite(Sample.AimYaw) && Finite(Sample.AimPitch) && std::ranges::all_of(Sample.Position, Finite);
	}

	struct MutantHistory
	{
		u32 TransformRevision = 0;
		WorkerNpcPose::Channels Motion;
	};

	WorkerStalkerCapture StalkerCapture;
	xr_array<Wire::MutantCombatantSnapshot, Ipc::MaxWorkerNpcs> MutantRecords{};
	xr_array<MutantHistory, Ipc::MaxWorkerNpcs> MotionHistory{};
	std::optional<u64> Completed;
	std::size_t MutantCount = 0;
};
}
