#include "StdAfx.h"
#include "CoopNpcPresentation.h"

#ifdef XR_MP_BUILD
#include "CoopMutantVisualPlan.h"
#include "CoopPresentationAssets.h"
#include "../../Include/xrRender/Kinematics.h"
#include "../../Include/xrRender/KinematicsAnimated.h"
#include "../../Include/xrRender/RenderVisual.h"
#include "../../Include/xrRender/animation_blend.h"
#include "../../xrEngine/IRenderable.h"
#include "../../xrNetServer/Multiplayer/CoopLanAdmission.h"

#include <algorithm>
#include <cmath>

namespace Multiplayer::Coop
{
namespace
{
const char* ReadProfileValue(const char* Section, const char* Key)
{
	return pSettings && pSettings->section_exist(Section) && pSettings->line_exist(Section, Key)
		? pSettings->r_string(Section, Key) : nullptr;
}

std::optional<MotionID> FindMotion(IKinematicsAnimated& Skeleton, const char* Profile, StalkerMotionChannel Channel, u16 Semantic)
{
	string32 Key{};
	switch (Channel)
	{
	case StalkerMotionChannel::Action: xr_sprintf(Key, "action_%u", static_cast<u32>(Semantic)); break;
	case StalkerMotionChannel::Locomotion: xr_sprintf(Key, "locomotion_%u", static_cast<u32>(Semantic)); break;
	case StalkerMotionChannel::CrouchIdle: xr_strcpy(Key, "idle_crouch"); break;
	case StalkerMotionChannel::Idle: xr_strcpy(Key, "idle"); break;
	case StalkerMotionChannel::Death: xr_strcpy(Key, "death"); break;
	}
	const char* Name = ReadProfileValue(Profile, Key);
	if (!Name || !*Name)
	{
		return {};
	}
	const auto Motion = Skeleton.ID_Cycle_Safe(Name);
	return Motion.valid() ? std::optional(Motion) : std::nullopt;
}

void ApplyMotionSample(IKinematicsAnimated& Skeleton, std::optional<MotionID> Motion, u16 Phase)
{
	const auto Fraction = CoopStalkerPhaseFraction(Phase);
	for (u16 Part = 0; Part < MAX_PARTS; ++Part)
	{
		auto* Track = Skeleton.LL_PartBlendsCount(Part) ? Skeleton.LL_PartBlend(Part, 0) : nullptr;
		if (!Motion)
		{
			if (Track)
			{
				Skeleton.LL_CloseCycle(Part);
			}
			continue;
		}
		if (!Track || Track->motionID != *Motion)
		{
			Track = Skeleton.LL_PlayCycle(Part, *Motion, false, 0.f, 0.f, 0.f, true, nullptr, nullptr);
			if (Track)
			{
				Track->notifies.clear();
			}
		}
		if (Track)
		{
			Track->timeCurrent = std::min(Track->timeTotal * Fraction, std::max(0.f, Track->timeTotal - EPS_S));
		}
	}
	auto* Bones = Skeleton.dcast_PKinematics();
	Bones->CalculateBones_Invalidate();
	Bones->CalculateBones(true);
}

template <class Snapshot>
void ApplyAuthoredMotion(IRenderVisual& Model, const Snapshot& Pose, const char* SectionFormat)
{
	if (auto* Skeleton = Model.dcast_PKinematicsAnimated())
	{
		string64 Section;
		xr_sprintf(Section, SectionFormat, Pose.AnimationProfileId);
		const auto Sample = SelectCoopNpcMotion(Pose, [&](StalkerMotionChannel Channel, u16 Semantic) {
			return FindMotion(*Skeleton, Section, Channel, Semantic);
		});
		ApplyMotionSample(*Skeleton, Sample.Motion, Sample.Phase);
	}
}
}

class CoopNpcVisual final : public IRenderable
{
public:
	CoopNpcVisual(EntityRef Ref, u32 Profile, bool Mutant) : Ref(Ref)
	{
		string32 Key;
		xr_sprintf(Key, "%u", Profile);
		BodyMesh = ReadProfileValue(Mutant ? "coop_mutant_bodies" : "coop_stalker_bodies", Key);
		if (Mutant)
		{
			CloakedMesh = ReadProfileValue("coop_mutant_cloaked_bodies", Key);
		}
	}

	~CoopNpcVisual() override
	{
		Hide();
	}

	void Apply(const Wire::StalkerCombatantSnapshot& Pose)
	{
		ProbeSample.reset();
		if (!SelectMesh(CoopMutantMesh::Body))
		{
			return;
		}
		constexpr f32 Units = PI_MUL_2 / 65536.f;
		renderable.xform.rotateY(-Pose.State.BodyYaw * Units);
		ApplyAuthoredMotion(*renderable.visual, Pose, "coop_stalker_animation_%u");
		Place(Pose.State);
	}

	void Apply(const Wire::MutantCombatantSnapshot& Pose)
	{
		ProbeSample.reset();
		const auto Plan = PlanCoopMutantVisual(Pose);
		if (!SelectMesh(Plan.Mesh))
		{
			return;
		}
		const auto& [Heading, Pitch, Bank] = Plan.Orientation;
		renderable.xform.setHPB(Heading, Pitch, Bank);
		ApplyAuthoredMotion(*renderable.visual, Pose, "coop_mutant_animation_%u");
		Place(Pose.State);
	}

	void Apply(const Wire::HumanCombatantSnapshot&) {}

	template <class Snapshot>
	void ProbeDraw(const Snapshot& Pose, u64 Owner, u32 Epoch, u32 Tick, const char* Kind) noexcept
	{
		if (!Registered)
		{
			return;
		}
		xr_array<u8, Wire::MaxCombatantRecordSize> Bytes;
		if (const auto Record = Wire::EncodeCombatantSnapshot(Pose, Bytes))
		{
			ProbeSample = {Owner, Epoch, Tick, crc32(Record->Payload.data(), Record->Payload.size()), Pose.IsDead(), Kind};
		}
	}

	void ProbeMutant(const Wire::MutantCombatantSnapshot& Pose, u64 Owner, u32 Epoch, u32 Tick) noexcept
	{
		const auto Visibility = Pose.Visibility();
		if (ProbeVisibility != Visibility)
		{
			Msg("COOP-005a mutant visibility owner=%llu epoch=%u body=%u generation=%u life=%u tick=%u state=%u",
				static_cast<unsigned long long>(Owner), Epoch, static_cast<unsigned>(Ref.ObjectId), Ref.Generation,
				Ref.LifeId, Tick, static_cast<unsigned>(Visibility));
			ProbeVisibility = Visibility;
		}
		ProbeDraw(Pose, Owner, Epoch, Tick, "mutant");
	}

	void renderable_Render() override
	{
		if (!Registered || !renderable.visual)
		{
			return;
		}
		::Render->set_Transform(&renderable.xform);
		::Render->add_Visual(renderable.visual);
		if (ProbeSample && ::Render->phase == IRender_interface::PHASE_NORMAL && !::Render->get_HUD())
		{
			const auto& Sample = *ProbeSample;
			Msg("COOP-005a %s draw owner=%llu epoch=%u body=%u generation=%u life=%u tick=%u dead=%u pose=%08x",
				Sample.Kind, static_cast<unsigned long long>(Sample.Owner), Sample.Epoch, static_cast<unsigned>(Ref.ObjectId),
				Ref.Generation, Ref.LifeId, Sample.Tick, static_cast<unsigned>(Sample.Dead), Sample.Digest);
			ProbeSample.reset();
			xrLogger::FlushLog();
		}
	}

	bool renderable_ShadowGenerate() override { return Registered; }
	bool renderable_ShadowReceive() override { return Registered; }
	const EntityRef Ref;

private:
	void Hide()
	{
		if (Registered)
		{
			spatial_unregister();
			Registered = false;
		}
	}

	[[nodiscard]] bool SelectMesh(CoopMutantMesh Desired)
	{
		if (Desired == CoopMutantMesh::None)
		{
			Hide();
			return false;
		}
		if (Desired != LoadedMesh)
		{
			Hide();
			::Render->model_Delete(renderable.visual);
			LoadedMesh = Desired;
			const char* Path = Desired == CoopMutantMesh::Body ? BodyMesh : CloakedMesh;
			if (CoopPresentationModelExists(Path))
			{
				renderable.visual = ::Render->model_Create(Path);
			}
		}
		return renderable.visual != nullptr;
	}

	void Place(const Wire::PublicCombatantState& State)
	{
		renderable.xform.c.set(State.Position[0], State.Position[1], State.Position[2]);
		const auto& ModelSphere = renderable.visual->getVisData().sphere;
		Fvector Center;
		renderable.xform.transform_tiny(Center, ModelSphere.P);
		if (!_valid(Center) || !std::isfinite(ModelSphere.R) || ModelSphere.R <= 0.f)
		{
			Hide();
			return;
		}
		if (Registered && Center.similar(SpatialComponent->sphere.P) && fsimilar(ModelSphere.R, SpatialComponent->sphere.R))
		{
			return;
		}
		SpatialComponent->sphere.set(Center, ModelSphere.R);
		if (Registered)
		{
			spatial_move();
		}
		else
		{
			spatial_register();
			Registered = true;
		}
	}

	struct DrawSample
	{
		u64 Owner;
		u32 Epoch;
		u32 Tick;
		u32 Digest;
		bool Dead;
		const char* Kind;
	};
	std::optional<DrawSample> ProbeSample;
	std::optional<Wire::SnapshotMutantVisibility> ProbeVisibility;
	const char* BodyMesh = nullptr;
	const char* CloakedMesh = nullptr;
	CoopMutantMesh LoadedMesh = CoopMutantMesh::None;
	bool Registered = false;
};

void CoopNpcPresentation::DestroyVisual::operator()(CoopNpcVisual* Visual) const noexcept
{
	xr_delete(Visual);
}

CoopNpcPresentation::CoopNpcPresentation() noexcept = default;
CoopNpcPresentation::~CoopNpcPresentation() = default;

bool CoopNpcPresentation::CanPresent(const Wire::CombatantSnapshot& Snapshot) noexcept
{
	const auto& State = Wire::GetPublicCombatantState(Snapshot);
	if (State.Participant != CoopNpcParticipant(State.Body.ObjectId))
	{
		return false;
	}
	if (const auto* Stalker = std::get_if<Wire::StalkerCombatantSnapshot>(&Snapshot))
	{
		return Stalker->AnimationProfileId != 0;
	}
	const auto* Mutant = std::get_if<Wire::MutantCombatantSnapshot>(&Snapshot);
	return Mutant && Mutant->AnimationProfileId != 0;
}

CoopNpcPresentation::View* CoopNpcPresentation::Find(EntityRef Body) noexcept
{
	const auto Result = std::ranges::find_if(Visuals, [&](const auto& Visual) { return Visual && Visual->Ref == Body; });
	return Result == Visuals.end() ? nullptr : &*Result;
}

bool CoopNpcPresentation::Spawn(const Wire::CombatantSnapshot& Snapshot) noexcept
{
	const auto Free = std::ranges::find_if(Visuals, [](const auto& Entry) { return !Entry; });
	if (Free == Visuals.end())
	{
		return false;
	}
	const auto& State = Wire::GetPublicCombatantState(Snapshot);
	try
	{
		auto Visual = xr_make_unique<CoopNpcVisual>(State.Body, State.BodyProfileId,
			std::holds_alternative<Wire::MutantCombatantSnapshot>(Snapshot));
		std::visit([&](const auto& Pose) { Visual->Apply(Pose); }, Snapshot);
		Free->reset(Visual.release());
		return true;
	}
	catch (...)
	{
		return false;
	}
}

bool CoopNpcPresentation::Apply(const Wire::CombatantSnapshot& Snapshot) noexcept
{
	auto* Visual = Find(Wire::GetPublicCombatantState(Snapshot).Body);
	if (!Visual)
	{
		return false;
	}
	try
	{
		std::visit([&](const auto& Pose) { (*Visual)->Apply(Pose); }, Snapshot);
		return true;
	}
	catch (...)
	{
		return false;
	}
}

void CoopNpcPresentation::ProbeDraw(const Wire::CombatantSnapshot& Snapshot, u64 Owner, u32 Epoch, u32 Tick) noexcept
{
	if (auto* Visual = Find(Wire::GetPublicCombatantState(Snapshot).Body))
	{
		if (const auto* Stalker = std::get_if<Wire::StalkerCombatantSnapshot>(&Snapshot))
		{
			(*Visual)->ProbeDraw(*Stalker, Owner, Epoch, Tick, "stalker");
		}
		if (const auto* Mutant = std::get_if<Wire::MutantCombatantSnapshot>(&Snapshot))
		{
			(*Visual)->ProbeMutant(*Mutant, Owner, Epoch, Tick);
		}
	}
}

void CoopNpcPresentation::Retire(EntityRef Body) noexcept
{
	if (auto* Visual = Find(Body))
	{
		Visual->reset();
	}
}

void CoopNpcPresentation::Reset() noexcept
{
	for (auto& Visual : Visuals)
	{
		Visual.reset();
	}
}
}
#endif
