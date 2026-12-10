#include "StdAfx.h"
#include "xrServer.h"
#include "Level.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/monsters/basemonster/base_monster.h"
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

struct NpcProfileSections
{
	const char* Native;
	const char* Bodies;
	const char* Animation;
};

constexpr NpcProfileSections StalkerSections{"coop_stalker_native_profiles", "coop_stalker_bodies", "coop_stalker_animation_%u"};
constexpr NpcProfileSections MutantSections{"coop_mutant_native_profiles", "coop_mutant_bodies", "coop_mutant_animation_%u"};

bool HasProfiles(NpcProfileSections Sections)
{
	return pSettings && pSettings->section_exist(Sections.Native) && pSettings->section_exist(Sections.Bodies);
}

const char* ReadNpcProfileValue(const char* Section, const char* Key)
{
	return pSettings->line_exist(Section, Key) ? pSettings->r_string(Section, Key) : nullptr;
}

std::optional<WorkerNpcProfile> MatchNativeNpcProfile(xr_string_view Visual, NpcProfileSections Sections)
{
	std::optional<WorkerNpcProfile> Match;
	for (const auto& Entry : pSettings->r_section(Sections.Native).Data)
	{
		const auto Body = Entry.first.size() ? ParseCoopNpcProfileId(Entry.first.c_str()) : std::nullopt;
		const auto Animation = Entry.second.size() ? ParseCoopNpcProfileId(Entry.second.c_str()) : std::nullopt;
		const auto* Mesh = Body ? ReadNpcProfileValue(Sections.Bodies, Entry.first.c_str()) : nullptr;
		if (Animation && Mesh && CoopNpcModelMatches(Visual, Mesh))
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

WorkerNpcMotion SampleNpcMotion(IKinematicsAnimated& Skeleton, const CBlend* Track,
	const CInifile::Sect& Profile, xr_string_view Prefix)
{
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
		const auto Semantic = ParseCoopNpcProfileId(Key.substr(Prefix.size()));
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
	xr_sprintf(Section, StalkerSections.Animation, Pose.Profile.Animation);
	if (!Skeleton || !pSettings->section_exist(Section))
	{
		return;
	}

	const auto& Profile = pSettings->r_section(Section);
	auto& Animation = Stalker.animation();
	Pose.Locomotion = SampleNpcMotion(*Skeleton, CurrentStalkerBlend(*Skeleton, Animation.legs()), Profile, "locomotion_");
	for (const auto* Pair : {&Animation.script(), &Animation.global(), &Animation.torso()})
	{
		Pose.Action = SampleNpcMotion(*Skeleton, CurrentStalkerBlend(*Skeleton, *Pair), Profile, "action_");
		if (Pose.Action.Semantic)
		{
			break;
		}
	}
	Pose.AnimationDriven = Stalker.animation_movement() != nullptr;
}

WorkerStalkerObservation ObserveNativeStalker(CAI_Stalker& Stalker, WorkerObjectLifetime Life, WorkerNpcProfile Profile,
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

Wire::SnapshotMutantVisibility EncodeVisibility(Multiplayer::WorkerMutantVisibility Visibility)
{
	switch (Visibility)
	{
	case Multiplayer::WorkerMutantVisibility::Hidden:
		return Wire::SnapshotMutantVisibility::Hidden;
	case Multiplayer::WorkerMutantVisibility::Cloaked:
		return Wire::SnapshotMutantVisibility::Cloaked;
	default:
		return Wire::SnapshotMutantVisibility::Visible;
	}
}

void SampleMutantAnimation(CBaseMonster& Monster, const WorkerNativeMutantPose& Native, WorkerMutantObservation& Pose)
{
	auto* Visual = Monster.Visual();
	auto* Skeleton = Visual ? Visual->dcast_PKinematicsAnimated() : nullptr;
	string64 Section;
	xr_sprintf(Section, MutantSections.Animation, Pose.Profile.Animation);
	if (!Skeleton || !pSettings->section_exist(Section))
	{
		return;
	}

	const auto& Profile = pSettings->r_section(Section);
	if (Native.Scripted)
	{
		Pose.Action = SampleNpcMotion(*Skeleton, Native.Script.Resolve(*Skeleton), Profile, "action_");
		return;
	}

	const auto* Global = Native.Global.Resolve(*Skeleton);
	Pose.Action = SampleNpcMotion(*Skeleton, Global, Profile, "action_");
	if (!Pose.Action.Semantic)
	{
		Pose.Action = SampleNpcMotion(*Skeleton, Native.Torso.Resolve(*Skeleton), Profile, "action_");
	}
	Pose.Locomotion = SampleNpcMotion(*Skeleton, Native.Legs.Resolve(*Skeleton), Profile, "locomotion_");
	if (!Pose.Locomotion.Semantic && (!Pose.Action.Semantic || Pose.Action.Playback != Global))
	{
		Pose.Locomotion = SampleNpcMotion(*Skeleton, Global, Profile, "locomotion_");
	}
}

WorkerMutantObservation ObserveNativeMutant(CBaseMonster& Monster, WorkerObjectLifetime Life, WorkerNpcProfile Profile,
	bool MatchingVisual)
{
	const auto Native = Monster.ReadWorkerMutantPose();
	WorkerMutantObservation Pose{.Life = Life, .Profile = Profile, .Position = Native.Position, .BodyYaw = Native.BodyYaw,
		.BodyPitch = Native.BodyPitch, .BodyRoll = Native.BodyRoll, .AimYaw = Native.AimYaw, .AimPitch = Native.AimPitch,
		.Visibility = EncodeVisibility(Native.Visibility), .Alive = Native.Alive, .Airborne = Native.Airborne,
		.AnimationDriven = Native.AnimationDriven, .TransformRevision = Native.TransformRevision};
	if (Native.Alive && MatchingVisual)
	{
		SampleMutantAnimation(Monster, Native, Pose);
	}
	return Pose;
}

template <typename Record>
auto ProfileForLife(const CGameObject& Object, const Record* Previous, NpcProfileSections Sections)
{
	const auto& Mesh = Object.cNameVisual();
	const xr_string_view Visual = Mesh.size() ? xr_string_view(Mesh.c_str()) : xr_string_view{};
	const auto Profile = Previous
		? std::optional(WorkerNpcProfile{Previous->State.BodyProfileId, Previous->AnimationProfileId})
		: MatchNativeNpcProfile(Visual, Sections);
	bool MatchingVisual = false;
	if (Profile)
	{
		string32 BodyKey;
		xr_sprintf(BodyKey, "%u", Profile->Body);
		const auto* PublishedMesh = ReadNpcProfileValue(Sections.Bodies, BodyKey);
		MatchingVisual = PublishedMesh && CoopNpcModelMatches(Visual, PublishedMesh);
	}
	return std::pair{Profile, MatchingVisual};
}
}

bool xrServer::PublishWorkerNpcs(u64 Completed) noexcept
{
	using namespace Multiplayer;
	using namespace Multiplayer::Coop;
	if (!Ipc::NativeWorkerTransportOpen())
	{
		return true;
	}

	const bool CaptureStalkers = !WorkerStalkerProbe && HasProfiles(StalkerSections);
	const bool CaptureMutants = HasProfiles(MutantSections);
	xr_array<WorkerStalkerObservation, Ipc::MaxWorkerNpcs> Stalkers;
	xr_array<WorkerMutantObservation, Ipc::MaxWorkerNpcs> Mutants;
	std::size_t StalkerCount = 0;
	std::size_t MutantCount = 0;
	const auto CapacityAvailable = [&]
	{
		if (StalkerCount + MutantCount < Ipc::MaxWorkerNpcs)
		{
			return true;
		}
		Msg("! COOP-005a worker NPC capture exceeds %u published bodies", unsigned(Ipc::MaxWorkerNpcs));
		return false;
	};

	auto& Objects = Level().Objects;
	for (u32 Index = 0; (CaptureStalkers || CaptureMutants) && Index < Objects.o_count(); ++Index)
	{
		auto* Object = Objects.o_get_by_iterator(Index)->cast_game_object();
		if (!Object || !Object->Local() || !Object->Ready() || Object->getDestroy() ||
			Object->object_removed() || Objects.net_Find(Object->ID()) != Object)
		{
			continue;
		}
		const auto Life = WorkerCombatantAt(Object->ID(), u64(-1));
		if (!Life)
		{
			continue;
		}

		auto* Stalker = CaptureStalkers ? Object->cast_stalker() : nullptr;
		auto* Monster = CaptureMutants ? Object->cast_base_monster() : nullptr;
		if (Stalker)
		{
			const auto [Profile, Matching] = ProfileForLife(*Stalker, WorkerPublicNpcs.FindStalker(*Life), StalkerSections);
			if (Profile)
			{
				if (!CapacityAvailable())
				{
					return false;
				}
				Stalkers[StalkerCount++] = ObserveNativeStalker(*Stalker, *Life, *Profile, Matching);
			}
		}
		else if (Monster && Monster->UsesWorkerSteering())
		{
			const auto [Profile, Matching] = ProfileForLife(*Monster, WorkerPublicNpcs.FindMutant(*Life), MutantSections);
			if (Profile)
			{
				if (!CapacityAvailable())
				{
					return false;
				}
				Mutants[MutantCount++] = ObserveNativeMutant(*Monster, *Life, *Profile, Matching);
			}
		}
	}

	if (!WorkerPublicNpcs.Commit(Completed, xr_span(Stalkers).first(StalkerCount), xr_span(Mutants).first(MutantCount)))
	{
		Msg("! COOP-005a invalid native NPC capture at worker tick %llu", static_cast<unsigned long long>(Completed));
		return false;
	}
	return true;
}

xr_span<const Multiplayer::Wire::StalkerCombatantSnapshot> xrServer::WorkerSurvivors::ReadPublicStalkers(u32 Tick) const noexcept
{
	return Server.WorkerPublicNpcs.ReadStalkers(Tick);
}

xr_span<const Multiplayer::Wire::MutantCombatantSnapshot> xrServer::WorkerSurvivors::ReadPublicMutants(u32 Tick) const noexcept
{
	return Server.WorkerPublicNpcs.ReadMutants(Tick);
}
