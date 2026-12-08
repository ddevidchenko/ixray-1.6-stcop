#pragma once

#include "WorkerObjectLifetime.h"
#include "../../xrNetServer/Multiplayer/CoopLanAdmission.h"
#include "../../xrNetServer/Multiplayer/CoopWorkerMapGameplay.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <numbers>

namespace Multiplayer::Coop
{
struct WorkerStalkerProfile
{
	u32 Body = 0;
	u32 Animation = 0;

	bool operator==(const WorkerStalkerProfile&) const = default;
};

struct WorkerStalkerMotion
{
	u16 Semantic = 0;
	f32 Phase = 0.f;
	const void* Playback = nullptr;
	u32 PlaybackGeneration = 0;
};

struct WorkerStalkerObservation
{
	WorkerObjectLifetime Life;
	WorkerStalkerProfile Profile;
	xr_array<f32, 3> Position{};
	xr_array<f32, 3> Velocity{};
	f32 BodyYaw = 0.f;
	f32 AimYaw = 0.f;
	f32 AimPitch = 0.f;
	Wire::SnapshotStance Stance = Wire::SnapshotStance::Standing;
	bool Alive = true;
	bool AnimationDriven = false;
	WorkerStalkerMotion Locomotion{};
	WorkerStalkerMotion Action{};
};

[[nodiscard]] inline std::optional<u32> ParseCoopStalkerProfileId(xr_string_view Text) noexcept
{
	if (Text.empty() || Text.front() < '1' || Text.front() > '9')
	{
		return {};
	}
	u32 Number = 0;
	const auto* End = Text.data() + Text.size();
	const auto Parsed = std::from_chars(Text.data(), End, Number);
	return Parsed.ec == std::errc{} && Parsed.ptr == End ? std::optional(Number) : std::nullopt;
}

[[nodiscard]] inline bool CoopStalkerModelMatches(xr_string_view First, xr_string_view Second) noexcept
{
	const auto Fold = [](char Ch) {
		if (Ch == '\\')
		{
			return '/';
		}
		return Ch >= 'A' && Ch <= 'Z' ? static_cast<char>(Ch + ('a' - 'A')) : Ch;
	};
	const auto Equal = [&](char Left, char Right) { return Fold(Left) == Fold(Right); };
	const auto StripOgf = [&](xr_string_view Path) {
		constexpr xr_string_view Extension = ".ogf";
		if (Path.size() >= Extension.size() &&
			std::ranges::equal(Path.substr(Path.size() - Extension.size()), Extension, Equal))
		{
			Path.remove_suffix(Extension.size());
		}
		return Path;
	};
	First = StripOgf(First);
	Second = StripOgf(Second);
	return !First.empty() && std::ranges::equal(First, Second, Equal);
}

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
	struct PlaybackKey
	{
		const void* Token = nullptr;
		u32 Generation = 0;

		bool operator==(const PlaybackKey&) const = default;
	};

	struct Channels
	{
		PlaybackKey Locomotion;
		PlaybackKey Action;
	};

	static bool IsValid(const WorkerStalkerObservation& Sample) noexcept
	{
		const auto Finite = [](f32 Component) { return std::isfinite(Component); };
		return Sample.Life.IsAssigned() && Sample.Life.Birth <= std::numeric_limits<u32>::max() &&
			Sample.Stance <= Wire::SnapshotStance::Crouched &&
			Finite(Sample.BodyYaw) && Finite(Sample.AimYaw) && Finite(Sample.AimPitch) &&
			std::ranges::all_of(Sample.Position, Finite) && std::ranges::all_of(Sample.Velocity, Finite);
	}

	static u16 EncodeYaw(f32 Yaw) noexcept
	{
		return static_cast<u16>(std::lround(std::fmod(Yaw, FullTurn) * AngleUnits));
	}

	static s16 EncodePitch(f32 Pitch) noexcept
	{
		return static_cast<s16>(std::lround(std::clamp(Pitch, -.25f * FullTurn, .25f * FullTurn) * AngleUnits));
	}

	static Wire::SnapshotAnimationChannel PackMotion(const WorkerStalkerMotion& Sample, u64 Tick,
		Wire::SnapshotAnimationChannel Before, PlaybackKey Previous, PlaybackKey& Current) noexcept
	{
		if (!Sample.Semantic || !Sample.Playback || !std::isfinite(Sample.Phase))
		{
			return {};
		}
		Current = {Sample.Playback, Sample.PlaybackGeneration};
		const u32 Start = Before.SemanticId == Sample.Semantic && Previous == Current ? Before.StartTick : static_cast<u32>(Tick);
		const auto Phase = static_cast<u16>(std::lround(std::clamp(Sample.Phase, 0.f, 1.f) * 65535.f));
		return {Sample.Semantic, Phase, Start};
	}

	static constexpr f32 FullTurn = 2.f * std::numbers::pi_v<f32>;
	static constexpr f32 AngleUnits = 65536.f / FullTurn;
	xr_array<Wire::StalkerCombatantSnapshot, Ipc::MaxWorkerStalkers> Records{};
	xr_array<Channels, Ipc::MaxWorkerStalkers> MotionHistory{};
	std::optional<u64> Completed;
	std::size_t Count = 0;
};
}
