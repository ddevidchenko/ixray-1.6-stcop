#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_animation_manager.h"
#include "stalker_movement_manager_smart_cover.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/RenderVisual.h"
#include "../Include/xrRender/animation_blend.h"
#include "../xrNetServer/CoopWorkerTransport.h"

namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;

constexpr const char* NativeProfiles = "coop_stalker_native_profiles";
constexpr const char* StalkerBodies = "coop_stalker_bodies";

const char* ReadStalkerProfileValue(const char* Section, const char* Key)
{
	return pSettings->line_exist(Section, Key) ? pSettings->r_string(Section, Key) : nullptr;
}

std::optional<WorkerStalkerProfile> MatchNativeStalkerProfile(xr_string_view Visual)
{
	std::optional<WorkerStalkerProfile> Match;
	for (const auto& Entry : pSettings->r_section(NativeProfiles).Data)
	{
		const auto Body = Entry.first.size() ? ParseCoopStalkerProfileId(Entry.first.c_str()) : std::nullopt;
		const auto Animation = Entry.second.size() ? ParseCoopStalkerProfileId(Entry.second.c_str()) : std::nullopt;
		const auto* Mesh = Body ? ReadStalkerProfileValue(StalkerBodies, Entry.first.c_str()) : nullptr;
		if (Animation && Mesh && CoopStalkerModelMatches(Visual, Mesh))
		{
			if (Match)
			{
				return {};
			}
			Match.emplace(*Body, *Animation);
		}
	}
	return Match;
}

// Animation pairs can outlive a blend. Confirm the pointer belongs to the
// current skeleton's active tracks before inspecting its playback.
const CBlend* CurrentStalkerBlend(IKinematicsAnimated& Skeleton, const CStalkerAnimationPair& Pair)
{
	const auto* Track = Pair.blend();
	if (!Pair.actual() || !Track || !Pair.animation().valid())
	{
		return nullptr;
	}
	for (u16 Part = 0; Part < MAX_PARTS; ++Part)
	{
		const auto Count = Skeleton.LL_PartBlendsCount(Part);
		for (u32 Index = 0; Index < Count; ++Index)
		{
			const auto* Active = Skeleton.LL_PartBlend(Part, Index);
			if (Active == Track && Active->motionID == Pair.animation() && Active->blendAmount > 0.f)
			{
				return Active;
			}
		}
	}
	return nullptr;
}

WorkerStalkerMotion SampleStalkerMotion(IKinematicsAnimated& Skeleton, const CStalkerAnimationPair& Pair,
	const CInifile::Sect& Profile, xr_string_view Prefix)
{
	const auto* Track = CurrentStalkerBlend(Skeleton, Pair);
	if (!Track || !std::isfinite(Track->timeTotal) || Track->timeTotal <= 0.f || !std::isfinite(Track->timeCurrent))
	{
		return {};
	}
	u16 Match = 0;
	for (const auto& Entry : Profile.Data)
	{
		const xr_string_view Key = Entry.first.size() ? xr_string_view(Entry.first.c_str()) : xr_string_view{};
		if (!Key.starts_with(Prefix) || !Entry.second.size())
		{
			continue;
		}
		const auto Semantic = ParseCoopStalkerProfileId(Key.substr(Prefix.size()));
		if (Semantic && *Semantic <= std::numeric_limits<u16>::max() &&
			Skeleton.ID_Cycle_Safe(Entry.second.c_str()) == Track->motionID)
		{
			if (Match)
			{
				return {};
			}
			Match = static_cast<u16>(*Semantic);
		}
	}
	return {Match, Track->timeCurrent / Track->timeTotal, Track, Track->GetPlaybackGeneration()};
}

void SampleStalkerAnimation(CAI_Stalker& Stalker, WorkerStalkerObservation& Pose)
{
	auto* Visual = Stalker.Visual();
	auto* Skeleton = Visual ? Visual->dcast_PKinematicsAnimated() : nullptr;
	string64 Section;
	xr_sprintf(Section, "coop_stalker_animation_%u", Pose.Profile.Animation);
	if (!Skeleton || !pSettings->section_exist(Section))
	{
		return;
	}

	const auto& Profile = pSettings->r_section(Section);
	auto& Animation = Stalker.animation();
	Pose.Locomotion = SampleStalkerMotion(*Skeleton, Animation.legs(), Profile, "locomotion_");
	for (const auto* Pair : {&Animation.script(), &Animation.global(), &Animation.torso()})
	{
		Pose.Action = SampleStalkerMotion(*Skeleton, *Pair, Profile, "action_");
		if (Pose.Action.Semantic)
		{
			break;
		}
	}
	Pose.AnimationDriven = Stalker.animation_movement() != nullptr;
}

WorkerStalkerObservation ObserveNativeStalker(CAI_Stalker& Stalker, WorkerObjectLifetime Life, WorkerStalkerProfile Profile,
	bool MatchingVisual)
{
	const bool Alive = Stalker.g_Alive();
	const auto& Position = Stalker.Position();
	Fvector Velocity{};
	if (Alive)
	{
		if (auto* Physics = Stalker.character_physics_support())
		{
			auto* Movement = Physics->movement();
			if (Movement->CharacterExist())
			{
				Movement->GetCharacterVelocity(Velocity);
			}
		}
	}

	const auto& Movement = Stalker.movement();
	const auto& Head = Movement.head_orientation().current;
	WorkerStalkerObservation Pose{.Life = Life, .Profile = Profile, .Position = {Position.x, Position.y, Position.z},
		.Velocity = {Velocity.x, Velocity.y, Velocity.z}, .BodyYaw = Movement.body_orientation().current.yaw,
		.AimYaw = Head.yaw, .AimPitch = std::isfinite(Head.pitch) ? angle_normalize_signed(Head.pitch) : Head.pitch,
		.Stance = Movement.body_state() == MonsterSpace::eBodyStateCrouch ? Wire::SnapshotStance::Crouched :
			Wire::SnapshotStance::Standing, .Alive = Alive};
	if (Alive && MatchingVisual)
	{
		SampleStalkerAnimation(Stalker, Pose);
	}
	return Pose;
}
}

bool xrServer::PublishWorkerStalkers(u64 Completed) noexcept
{
	using namespace Multiplayer;
	using namespace Multiplayer::Coop;
	if (!Ipc::NativeWorkerTransportOpen() || WorkerStalkerProbe)
	{
		return true;
	}

	if (!pSettings || !pSettings->section_exist(NativeProfiles) || !pSettings->section_exist(StalkerBodies))
	{
		return WorkerPublicStalkers.Commit(Completed, {});
	}

	xr_array<WorkerStalkerObservation, Ipc::MaxWorkerStalkers> Observations;
	std::size_t Count = 0;
	auto& Objects = Level().Objects;
	for (u32 Index = 0; Index < Objects.o_count(); ++Index)
	{
		auto* Stalker = Objects.o_get_by_iterator(Index)->cast_stalker();
		if (!Stalker || !Stalker->Local() || !Stalker->Ready() || Stalker->getDestroy() ||
			Stalker->object_removed() || Objects.net_Find(Stalker->ID()) != Stalker)
		{
			continue;
		}
		const auto Life = WorkerCombatantAt(Stalker->ID(), u64(-1));
		if (!Life)
		{
			continue;
		}
		const auto NativeMesh = Stalker->cNameVisual();
		const xr_string_view Visual = NativeMesh.size() ? xr_string_view(NativeMesh.c_str()) : xr_string_view{};
		const auto* Previous = WorkerPublicStalkers.Find(*Life);
		const auto Profile = Previous
			? std::optional(WorkerStalkerProfile{Previous->State.BodyProfileId, Previous->AnimationProfileId})
			: MatchNativeStalkerProfile(Visual);
		if (!Profile)
		{
			continue;
		}
		if (Count == Observations.size())
		{
			Msg("! COOP-005a worker stalker capture exceeds %u published bodies", unsigned(Ipc::MaxWorkerStalkers));
			return false;
		}
		string32 BodyKey;
		xr_sprintf(BodyKey, "%u", Profile->Body);
		const auto* PublishedMesh = ReadStalkerProfileValue(StalkerBodies, BodyKey);
		Observations[Count++] = ObserveNativeStalker(*Stalker, *Life, *Profile,
			PublishedMesh && CoopStalkerModelMatches(Visual, PublishedMesh));
	}

	if (!WorkerPublicStalkers.Commit(Completed, xr_span(Observations).first(Count)))
	{
		Msg("! COOP-005a invalid native stalker capture at worker tick %llu", static_cast<unsigned long long>(Completed));
		return false;
	}
	return true;
}

xr_span<const Multiplayer::Wire::StalkerCombatantSnapshot> xrServer::WorkerSurvivors::ReadPublicStalkers(u32 Tick) const noexcept
{
	return Server.WorkerPublicStalkers.Read(Tick);
}
