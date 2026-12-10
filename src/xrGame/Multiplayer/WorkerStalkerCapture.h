#pragma once

#include "WorkerObjectLifetime.h"
#include "WorkerNpcPose.h"
#include "../../xrNetServer/Multiplayer/CoopLanAdmission.h"
#include "../../xrNetServer/Multiplayer/CoopWorkerMapGameplay.h"

#include <limits>

namespace Multiplayer::Coop
{
struct WorkerStalkerObservation
{
	WorkerObjectLifetime Life;
	WorkerNpcProfile Profile;
	xr_array<f32, 3> Position{};
	xr_array<f32, 3> Velocity{};
	f32 BodyYaw = 0.f;
	f32 AimYaw = 0.f;
	f32 AimPitch = 0.f;
	Wire::SnapshotStance Stance = Wire::SnapshotStance::Standing;
	bool Alive = true;
	bool AnimationDriven = false;
	WorkerNpcMotion Locomotion{};
	WorkerNpcMotion Action{};
};

// Replaces a complete public image at the worker's commit boundary. A failed
// capture leaves the previously committed image readable at its original tick.
class WorkerStalkerCapture
{
public:
	[[nodiscard]] bool Commit(u64 Tick, xr_span<const WorkerStalkerObservation> Observations) noexcept
	{
		if ((Completed && Tick <= *Completed) || Observations.size() > Records.size())
		{
			return false;
		}

		using namespace WorkerNpcPose;
		decltype(Records) Next{};
		decltype(MotionHistory) NextMotionHistory{};
		for (std::size_t Index = 0; Index < Observations.size(); ++Index)
		{
			const auto& Sample = Observations[Index];
			if (!IsValid(Sample) || std::ranges::any_of(xr_span(Next).first(Index), [&](const auto& Entry) {
				return Entry.State.Body.ObjectId == Sample.Life.Id;
			}))
			{
				return false;
			}

			const auto* Prior = Find(Sample.Life);
			const auto Birth = static_cast<u32>(Sample.Life.Birth);
			const bool Dead = !Sample.Alive || (Prior && Prior->IsDead());
			auto& Record = Next[Index];
			Record.State = {.Participant = CoopNpcParticipant(Sample.Life.Id), .Body = {Sample.Life.Id, Birth, Birth},
				.BodyProfileId = Prior ? Prior->State.BodyProfileId : Sample.Profile.Body, .Position = Sample.Position,
				.Velocity = Sample.Velocity, .BodyYaw = EncodeYaw(Sample.BodyYaw), .AimYaw = EncodeYaw(Sample.AimYaw),
				.AimPitch = EncodePitch(Sample.AimPitch), .Stance = Sample.Stance, .Flags = Dead ? Wire::SnapshotStalkerDead : u8{0}};
			Record.AnimationProfileId = Prior ? Prior->AnimationProfileId : Sample.Profile.Animation;
			if (!Record.State.BodyProfileId || !Record.AnimationProfileId)
			{
				return false;
			}

			if (!Dead)
			{
				auto& History = NextMotionHistory[Index];
				const auto* Before = Prior ? &MotionHistory[Prior - Records.data()] : nullptr;
				Record.Locomotion = PackMotion(Sample.Locomotion, Tick, Prior ? Prior->Locomotion : Wire::SnapshotAnimationChannel{},
					Before ? Before->Locomotion : PlaybackKey{}, History.Locomotion);
				Record.Action = PackMotion(Sample.Action, Tick, Prior ? Prior->Action : Wire::SnapshotAnimationChannel{},
					Before ? Before->Action : PlaybackKey{}, History.Action);
				if (Sample.AnimationDriven && (Record.Locomotion.SemanticId || Record.Action.SemanticId))
				{
					Record.RootMotion = Wire::SnapshotRootMotion::AnimationDriven;
				}
			}
		}

		Records = Next;
		MotionHistory = NextMotionHistory;
		Count = Observations.size();
		Completed = Tick;
		return true;
	}

	[[nodiscard]] xr_span<const Wire::StalkerCombatantSnapshot> Read(u32 Tick) const noexcept
	{
		return Completed && static_cast<u32>(*Completed) == Tick ? xr_span(Records).first(Count) :
			xr_span<const Wire::StalkerCombatantSnapshot>{};
	}

	[[nodiscard]] const Wire::StalkerCombatantSnapshot* Find(WorkerObjectLifetime Life) const noexcept
	{
		const auto Active = xr_span(Records).first(Count);
		const auto Found = std::ranges::find_if(Active, [&](const auto& Entry) {
			return Entry.State.Body.ObjectId == Life.Id && Entry.State.Body.Generation == Life.Birth;
		});
		return Found == Active.end() ? nullptr : &*Found;
	}

private:
	static bool IsValid(const WorkerStalkerObservation& Sample) noexcept
	{
		const auto Finite = [](f32 Component) { return std::isfinite(Component); };
		return Sample.Life.IsAssigned() && Sample.Life.Birth <= std::numeric_limits<u32>::max() &&
			Sample.Stance <= Wire::SnapshotStance::Crouched &&
			Finite(Sample.BodyYaw) && Finite(Sample.AimYaw) && Finite(Sample.AimPitch) &&
			std::ranges::all_of(Sample.Position, Finite) && std::ranges::all_of(Sample.Velocity, Finite);
	}

	xr_array<Wire::StalkerCombatantSnapshot, Ipc::MaxWorkerStalkers> Records{};
	xr_array<WorkerNpcPose::Channels, Ipc::MaxWorkerStalkers> MotionHistory{};
	std::optional<u64> Completed;
	std::size_t Count = 0;
};
}
