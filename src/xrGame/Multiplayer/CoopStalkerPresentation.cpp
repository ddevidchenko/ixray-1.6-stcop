#include "StdAfx.h"
#include "CoopStalkerPresentation.h"

#ifdef XR_MP_BUILD
#include "CoopPresentationAssets.h"
#include "CoopStalkerMotion.h"
#include "../../Include/xrRender/Kinematics.h"
#include "../../Include/xrRender/KinematicsAnimated.h"
#include "../../Include/xrRender/RenderVisual.h"
#include "../../Include/xrRender/animation_blend.h"
#include "../../xrEngine/IRenderable.h"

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

void ApplyMotionSample(IKinematicsAnimated& Skeleton, const Wire::StalkerCombatantSnapshot& Snapshot)
{
	string64 Profile;
	xr_sprintf(Profile, "coop_stalker_animation_%u", Snapshot.AnimationProfileId);
	const auto Sample = SelectCoopStalkerMotion(Snapshot, [&](StalkerMotionChannel Channel, u16 Semantic) {
		return FindMotion(Skeleton, Profile, Channel, Semantic);
	});
	const auto Phase = CoopStalkerPhaseFraction(Sample.Phase);
	for (u16 Part = 0; Part < MAX_PARTS; ++Part)
	{
		auto* Track = Skeleton.LL_PartBlendsCount(Part) ? Skeleton.LL_PartBlend(Part, 0) : nullptr;
		if (!Sample.Motion)
		{
			if (Track)
			{
				Skeleton.LL_CloseCycle(Part);
			}
			continue;
		}
		if (!Track || Track->motionID != *Sample.Motion)
		{
			Track = Skeleton.LL_PlayCycle(Part, *Sample.Motion, false, 0.f, 0.f, 0.f, true, nullptr, nullptr);
			if (Track)
			{
				Track->notifies.clear();
			}
		}
		if (Track)
		{
			Track->timeCurrent = std::min(Track->timeTotal * Phase,
				std::max(0.f, Track->timeTotal - EPS_S));
		}
	}
	auto* Bones = Skeleton.dcast_PKinematics();
	Bones->CalculateBones_Invalidate();
	Bones->CalculateBones(true);
}
}

class CoopStalkerVisual final : public IRenderable
{
public:
	explicit CoopStalkerVisual(EntityRef Ref) : Ref(Ref) {}
	~CoopStalkerVisual() override
	{
		if (Registered)
		{
			spatial_unregister();
		}
	}

	[[nodiscard]] bool Load(const char* Mesh)
	{
		renderable.visual = ::Render->model_Create(Mesh);
		return renderable.visual != nullptr;
	}

	void Apply(const Wire::StalkerCombatantSnapshot& Snapshot)
	{
		ProbeSample.reset();
		const auto& State = Snapshot.State;
		constexpr f32 WireAngleRadians = PI_MUL_2 / 65536.f;
		renderable.xform.rotateY(-State.BodyYaw * WireAngleRadians);
		renderable.xform.c.set(State.Position[0], State.Position[1], State.Position[2]);

		if (auto* Animated = renderable.visual->dcast_PKinematicsAnimated())
		{
			ApplyMotionSample(*Animated, Snapshot);
		}

		const auto& ModelSphere = renderable.visual->getVisData().sphere;
		Fvector Center;
		renderable.xform.transform_tiny(Center, ModelSphere.P);
		if (!_valid(Center) || !std::isfinite(ModelSphere.R) || ModelSphere.R <= 0.f)
		{
			if (Registered)
			{
				spatial_unregister();
				Registered = false;
			}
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

	void ProbeDraw(const Wire::StalkerCombatantSnapshot& Snapshot, u64 Owner, u32 Epoch, u32 Tick) noexcept
	{
		xr_array<u8, Wire::StalkerCombatantRecordSize> Bytes;
		if (const auto Record = Wire::EncodeCombatantSnapshot(Snapshot, Bytes))
		{
			ProbeSample = {Owner, Epoch, Tick, crc32(Record->Payload.data(), Record->Payload.size()), Snapshot.IsDead()};
		}
	}

	void renderable_Render() override
	{
		::Render->set_Transform(&renderable.xform);
		::Render->add_Visual(renderable.visual);
		if (ProbeSample && ::Render->phase == IRender_interface::PHASE_NORMAL && !::Render->get_HUD())
		{
			const auto& Sample = *ProbeSample;
			Msg("COOP-005a stalker draw owner=%llu epoch=%u body=%u generation=%u life=%u tick=%u dead=%u pose=%08x",
				static_cast<unsigned long long>(Sample.Owner), Sample.Epoch, static_cast<unsigned>(Ref.ObjectId),
				Ref.Generation, Ref.LifeId, Sample.Tick, static_cast<unsigned>(Sample.Dead), Sample.Digest);
			ProbeSample.reset();
			xrLogger::FlushLog();
		}
	}

	bool renderable_ShadowGenerate() override { return true; }
	bool renderable_ShadowReceive() override { return true; }

	const EntityRef Ref;

private:
	struct DrawSample
	{
		u64 Owner;
		u32 Epoch;
		u32 Tick;
		u32 Digest;
		bool Dead;
	};

	std::optional<DrawSample> ProbeSample;
	bool Registered = false;
};

void CoopStalkerPresentation::DestroyVisual::operator()(CoopStalkerVisual* Visual) const noexcept
{
	xr_delete(Visual);
}

CoopStalkerPresentation::CoopStalkerPresentation() noexcept = default;
CoopStalkerPresentation::~CoopStalkerPresentation() = default;

CoopStalkerPresentation::View* CoopStalkerPresentation::Find(EntityRef Body) noexcept
{
	const auto Result = std::ranges::find_if(Visuals, [&](const auto& Visual) { return Visual && Visual->Ref == Body; });
	return Result == Visuals.end() ? nullptr : &*Result;
}

bool CoopStalkerPresentation::Spawn(const Wire::StalkerCombatantSnapshot& Snapshot) noexcept
{
	string32 BodyProfile;
	xr_sprintf(BodyProfile, "%u", Snapshot.State.BodyProfileId);
	const char* Mesh = ReadProfileValue("coop_stalker_bodies", BodyProfile);
	try
	{
		if (!CoopPresentationModelExists(Mesh))
		{
			return true;
		}
		const auto Free = std::ranges::find_if(Visuals, [](const auto& Entry) { return !Entry; });
		if (Free == Visuals.end())
		{
			return false;
		}
		auto Visual = xr_make_unique<CoopStalkerVisual>(Snapshot.State.Body);
		if (Visual->Load(Mesh))
		{
			Visual->Apply(Snapshot);
			Free->reset(Visual.release());
		}
		return true;
	}
	catch (...)
	{
		return false;
	}
}

void CoopStalkerPresentation::Apply(const Wire::StalkerCombatantSnapshot& Snapshot) noexcept
{
	if (auto* Visual = Find(Snapshot.State.Body))
	{
		(*Visual)->Apply(Snapshot);
	}
}

void CoopStalkerPresentation::ProbeDraw(const Wire::StalkerCombatantSnapshot& Snapshot, u64 Owner, u32 Epoch, u32 Tick) noexcept
{
	if (auto* Visual = Find(Snapshot.State.Body))
	{
		(*Visual)->ProbeDraw(Snapshot, Owner, Epoch, Tick);
	}
}

void CoopStalkerPresentation::Retire(EntityRef Body) noexcept
{
	if (auto* Visual = Find(Body))
	{
		Visual->reset();
	}
}

void CoopStalkerPresentation::Reset() noexcept
{
	for (auto& Visual : Visuals)
	{
		Visual.reset();
	}
}
}
#endif
